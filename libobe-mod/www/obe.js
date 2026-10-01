// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

'use strict';

// Note that everything is scoped to this block so that nothing leaks into
// the global scope (and shadows the browser's own names).
//
{
  // The status dashboard.
  //
  // Poll the status report served by mod_obe next to this page (see
  // serialize_status_report() for its format) and show its metrics, with
  // their peak and average, and the selected one charted, over the time the
  // page has been open (up to history_period).
  //
  // The page is built with the PocketBase superuser UI styles and follows its
  // conventions: the chart is drawn with uPlot the way the PocketBase logs
  // chart is, missing values show as N/A, and the dates are shown as
  // YYYY-MM-DD HH:mm:ss.

  const poll_period = 2000;                 // Milliseconds.
  const history_period = 15 * 60 * 1000;    // Milliseconds.

  // The formats of the metric values.
  //
  const formats =
  {
    count: (v) => Math.round (v).toLocaleString (),

    // Up to one decimal, which is all the precision that matters.
    //
    percent: (v) =>
      v.toLocaleString (undefined, {maximumFractionDigits: 1}) + '%',

    // From microseconds.
    //
    duration: (v) => v < 1000
      ? Math.round (v) + ' µs'
      : (v / 1000).toLocaleString (undefined, {maximumFractionDigits: 1}) +
        ' ms'
  };

  // The metrics, in the order shown, each with how to read it from a report
  // of the running server and how to format it.
  //
  const metrics =
  [
    {
      key:    'players',
      name:   'Players online',
      hint:   'The players logged in to the lobby',
      icon:   'ri-group-line',
      format: formats.count,
      read:   (r) => r.players
    },
    {
      key:    'connections',
      name:   'Connections',
      hint:   'The open connections, including the clients yet to log in',
      icon:   'ri-links-line',
      format: formats.count,
      read:   (r) => r.connections
    },
    {
      key:    'busy',
      name:   'Event loop busy',
      hint:   'The share of the last second spent handling events',
      icon:   'ri-cpu-line',
      format: formats.percent,
      read:   (r) => r.loop !== undefined ? r.loop.busy / 1e4 : null
    },
    {
      key:    'batch',
      name:   'Longest event batch',
      hint:   'The longest an event waited to be handled in the last second',
      icon:   'ri-hourglass-line',
      format: formats.duration,
      read:   (r) => r.loop !== undefined ? r.loop.max : null
    },
    {
      key:    'event',
      name:   'Longest event',
      hint:   'The longest an event took to handle in the last second',
      icon:   'ri-timer-line',
      format: formats.duration,
      read:   (r) => r.loop !== undefined ? r.loop.handler : null
    }
  ];

  const $ = (id) => document.getElementById (id);

  // State.
  //

  let report = null;   // The last report or null if the last poll failed.
  let received = 0;    // When the last report was received (local time).
  let selected = metrics[0];

  // The samples, oldest first, each with the time it was taken (Unix time,
  // in seconds, for the chart) and the metric values, which are null while
  // the server is not running or the report is unavailable.
  //
  let samples = [];

  // Formatting.
  //

  function pad (n, w = 2)
  {
    return String (n).padStart (w, '0');
  }

  // Format the Unix time (in seconds) as YYYY-MM-DD HH:mm:ss, local time.
  //
  function format_date (s)
  {
    const d = new Date (s * 1000);

    return `${d.getFullYear ()}-${pad (d.getMonth () + 1)}-` +
           `${pad (d.getDate ())} ${pad (d.getHours ())}:` +
           `${pad (d.getMinutes ())}:${pad (d.getSeconds ())}`;
  }

  function format_clock (s)
  {
    const d = new Date (s * 1000);
    return `${pad (d.getHours ())}:${pad (d.getMinutes ())}:` +
           `${pad (d.getSeconds ())}`;
  }

  // Format a duration in seconds as, for example, 3d 4h 12m or 4m 2s,
  // keeping the two most significant units.
  //
  function format_uptime (s)
  {
    const units = [['d', 86400], ['h', 3600], ['m', 60], ['s', 1]];

    let parts = [];
    for (const [n, u] of units)
    {
      if (s >= u || parts.length !== 0 || u === 1)
      {
        parts.push (Math.floor (s / u) + n);
        s %= u;
      }

      if (parts.length === 2)
        break;
    }

    return parts.join (' ');
  }

  // Set the element content to the formatted value or to N/A if missing.
  //
  function show (e, v, format)
  {
    const missing = v === null || v === undefined;

    e.classList.toggle ('missing-value', missing);
    e.textContent = missing ? 'N/A' : format (v);
  }

  // Color scheme.
  //
  // Automatic (following the system), light, or dark, as chosen with the
  // header picker and remembered in this browser. It is applied before the
  // page is first shown (see the end of this file) to avoid a flash.
  //

  const scheme_key = 'obeColorScheme';
  const dark_media = window.matchMedia ('(prefers-color-scheme: dark)');

  function chosen_scheme ()
  {
    try
    {
      const s = localStorage.getItem (scheme_key);
      return s === 'light' || s === 'dark' ? s : '';
    }
    catch (e)
    {
      return '';
    }
  }

  function active_scheme ()
  {
    const s = chosen_scheme ();
    return s !== '' ? s : dark_media.matches ? 'dark' : 'light';
  }

  let animation_timer = null;

  function apply_scheme ()
  {
    const html = document.documentElement;
    const s = active_scheme ();

    if (html.dataset.colorScheme === s)
      return;

    // Like PocketBase, disable the animations for a moment, so that the
    // colors change at once rather than transition one by one.
    //
    clearTimeout (animation_timer);
    html.style.setProperty ('--animationSpeed', '0');
    html.dataset.colorScheme = s;
    animation_timer = setTimeout (
      () => html.style.removeProperty ('--animationSpeed'), 100);

    render_scheme_picker ();
    create_chart (); // Its colors are resolved when it is created.
  }

  function render_scheme_picker ()
  {
    const icon = $('color-scheme-icon');

    if (icon === null)
      return;

    icon.className = active_scheme () === 'dark' ? 'ri-moon-line'
                                                  : 'ri-sun-line';

    const s = chosen_scheme ();
    for (const b of document.querySelectorAll ('[data-scheme]'))
      b.classList.toggle ('active', b.dataset.scheme === s);
  }

  function choose_scheme (s)
  {
    try
    {
      if (s === '')
        localStorage.removeItem (scheme_key);
      else
        localStorage.setItem (scheme_key, s);
    }
    catch (e) {}

    $('color-scheme-dropdown').hidePopover ();
    apply_scheme ();
    render_scheme_picker ();
  }

  // Tooltips.
  //
  // Shown for the elements with the data-tooltip attribute, styled and placed
  // like the PocketBase ones (see vendor/pocketbase/tooltip.css), below the
  // element unless data-tooltip-position says otherwise.
  //

  let tooltip = null;

  function show_tooltip (e)
  {
    tooltip.textContent = e.dataset.tooltip;
    tooltip.showPopover ();

    const r = e.getBoundingClientRect ();
    const w = tooltip.offsetWidth, h = tooltip.offsetHeight;
    const gap = 5;

    let left, top;
    switch (e.dataset.tooltipPosition)
    {
    case 'right':
      left = r.right + gap;
      top = r.top + (r.height - h) / 2;
      break;
    case 'bottom-right':
      left = r.right - w;
      top = r.bottom + gap;
      break;
    default:
      left = r.left + (r.width - w) / 2;
      top = r.bottom + gap;
    }

    const vw = document.documentElement.clientWidth;
    const vh = document.documentElement.clientHeight;

    tooltip.style.left = Math.max (0, Math.min (left, vw - w)) + 'px';
    tooltip.style.top = Math.max (0, Math.min (top, vh - h)) + 'px';
  }

  function init_tooltips ()
  {
    tooltip = document.createElement ('div');
    tooltip.className = 'pb-tooltip';
    tooltip.popover = 'manual';
    tooltip.setAttribute ('aria-hidden', 'true');
    document.body.appendChild (tooltip);

    for (const e of document.querySelectorAll ('[data-tooltip]'))
    {
      e.addEventListener ('mouseenter', () => show_tooltip (e));
      e.addEventListener ('focus', () => show_tooltip (e));
      e.addEventListener ('mouseleave', () => tooltip.hidePopover ());
      e.addEventListener ('blur', () => tooltip.hidePopover ());
      e.addEventListener ('click', () => tooltip.hidePopover ());
    }
  }

  // Chart.
  //
  // The selected metric over time, drawn with uPlot with the options of the
  // PocketBase logs chart (see its logsChart.js) except that the series is a
  // line (the samples are momentary values rather than hourly totals) and the
  // time scale is the history period up to the last sample.
  //

  let chart = null;

  function chart_height ()
  {
    return document.body.clientWidth > 600 &&
           document.body.clientHeight >= 720 ? 150 : 100;
  }

  function chart_data ()
  {
    return [samples.map ((s) => s.time),
            samples.map ((s) => s[selected.key])];
  }

  // Show the value of the sample under the cursor (see the PocketBase logs
  // chart tooltip and uPlot's tooltips demo).
  //
  function tooltip_plugin ()
  {
    let tip = null;

    return {
      hooks: {
        init: (u) =>
        {
          tip = document.createElement ('div');
          tip.className = 'chart-tooltip hidden';
          tip.innerHTML = '<div class="content-primary"></div>' +
                          '<div class="content-secondary"></div>';
          u.over.appendChild (tip);

          u.over.addEventListener ('mouseleave',
                                   () => tip.classList.add ('hidden'));
        },
        setCursor: (u) =>
        {
          const i = u.cursor.idx;
          const x = i !== null ? u.data[0][i] : null;
          const y = i !== null ? u.data[1][i] : null;

          if (x === null || x === undefined || y === null || y === undefined)
          {
            tip.classList.add ('hidden');
            return;
          }

          tip.children[0].textContent = selected.format (y);
          tip.children[1].textContent =
            selected.name + ' at ' + format_clock (x);
          tip.classList.remove ('hidden');

          // Above the point, kept within the chart.
          //
          const left = Math.round (u.valToPos (x, 'x'));
          const top = Math.round (u.valToPos (y, 'y'));
          const w = tip.offsetWidth, h = tip.offsetHeight;
          const gap = 5;

          tip.style.left =
            Math.max (0, Math.min (left - w / 2, u.over.clientWidth - w)) +
            'px';
          tip.style.top = (top - h - gap >= 0 ? top - h - gap
                                              : top + gap) + 'px';
        }
      }
    };
  }

  function create_chart ()
  {
    const el = $('chart');

    if (el === null || typeof uPlot === 'undefined')
      return;

    const style = window.getComputedStyle (el);
    const color = (v) => style.getPropertyValue (v).trim ();

    const grid_txt = color ('--surfaceTxtHintColor');
    const grid = color ('--surfaceAlt1Color');
    const stroke = color ('--surfaceAlt4Color');
    const fill = color ('--surfaceAlt2Color');

    const axis_line = {show: true, stroke: grid, width: 1};
    const axis_ticks = {show: true, stroke: grid, width: 1, size: 5};

    const opts = {
      width: el.clientWidth,
      height: chart_height (),
      legend: {show: false},
      cursor: {x: false, y: false},
      scales: {
        x: {
          // The history period up to the last sample, so that the chart fills
          // up from the right.
          //
          range: (u, min, max) =>
          {
            const end = samples.length !== 0
              ? samples[samples.length - 1].time
              : Date.now () / 1000;

            return [end - history_period / 1000, end];
          }
        },
        y: {
          range: {
            min: {pad: 0.2, soft: 0, mode: 1},
            max: {pad: 0.2, soft: 0, mode: 2}
          }
        }
      },
      series: [
        {},
        {
          points: {show: false},
          width: 2,
          fill: fill,
          stroke: stroke,
          spanGaps: false
        }
      ],
      axes: [
        {
          show: true,
          size: 35,
          lineGap: 1,
          space: 60,
          stroke: grid_txt,
          incrs: [60, 60 * 2, 60 * 5, 60 * 10, 60 * 15],
          // incr default        year            month day             hour min
          // sec mode
          values: [
            [60, '{h}:{mm}{aa}', '\n{MMM} {DD}', null, '\n{MMM} {DD}', null,
             null, null, 1]
          ],
          grid: axis_line,
          ticks: axis_ticks
        },
        {
          show: true,
          size: 70,
          stroke: grid_txt,
          values: (u, splits) => splits.map ((v) => selected.format (v)),

          // Whole steps for the counts, so that no two labels read the same.
          //
          incrs: selected.format === formats.count
            ? [1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000]
            : undefined,
          grid: axis_line,
          ticks: axis_ticks
        }
      ],
      plugins: [tooltip_plugin ()]
    };

    if (chart !== null)
      chart.destroy ();

    chart = new uPlot (opts, chart_data (), el);
    el.setAttribute ('aria-label', selected.name + ' over time');
  }

  function update_chart ()
  {
    if (chart !== null)
      chart.setData (chart_data ());
  }

  // Metrics table.
  //

  // Create the metric rows, each selecting its metric for the chart.
  //
  function create_rows ()
  {
    const body = $('metrics');

    for (const m of metrics)
    {
      const tr = document.createElement ('tr');
      tr.className = 'handle';
      tr.tabIndex = 0;
      tr.dataset.metric = m.key;
      tr.innerHTML =
        '<td class="col-metric">' +
          '<div class="inline-flex gap-10">' +
            `<i class="${m.icon}" aria-hidden="true"></i>` +
            '<div>' +
              '<div class="content-primary"></div>' +
              '<div class="content-secondary"></div>' +
            '</div>' +
          '</div>' +
        '</td>' +
        '<td class="col-value" data-label="Current"></td>' +
        '<td class="col-value" data-label="Peak"></td>' +
        '<td class="col-value" data-label="Average"></td>' +
        '<td class="col-meta">' +
          '<i class="ri-arrow-right-line" aria-hidden="true"></i>' +
        '</td>';

      tr.querySelector ('.content-primary').textContent = m.name;
      tr.querySelector ('.content-secondary').textContent = m.hint;

      const select = () =>
      {
        selected = m;
        render_rows ();
        create_chart ();
      };

      tr.addEventListener ('click', select);
      tr.addEventListener ('keydown', (e) =>
      {
        if (e.key === 'Enter' || e.key === ' ')
        {
          e.preventDefault ();
          select ();
        }
      });

      body.appendChild (tr);
    }
  }

  function render_rows ()
  {
    for (const m of metrics)
    {
      const tr = document.querySelector (`tr[data-metric="${m.key}"]`);
      const [current, peak, average] = tr.querySelectorAll ('.col-value');

      const vs = samples.map ((s) => s[m.key]).filter ((v) => v !== null);
      const last = samples.length !== 0
        ? samples[samples.length - 1][m.key]
        : null;

      show (current, last, m.format);
      show (peak, vs.length !== 0 ? Math.max (...vs) : null, m.format);
      const sum = vs.reduce ((a, v) => a + v, 0);
      show (average, vs.length !== 0 ? sum / vs.length : null, m.format);

      tr.classList.toggle ('active', m === selected);
      tr.setAttribute ('aria-selected', m === selected ? 'true' : 'false');
    }
  }

  // Report.
  //

  function render_state ()
  {
    const r = report;
    const state = $('state');
    const alert = $('alert');

    let s, text, message = null, level = null;

    if (r === null)
    {
      s = 'unavailable';
      text = 'Unavailable';
      level = 'warning';
      message = 'The status report cannot be retrieved. Check that the web ' +
                'server is running and serves it (see mod_obe).';
    }
    else if (!r.online)
    {
      s = 'offline';
      text = 'Offline';
      level = 'danger';
      message = r.updated !== undefined
        ? 'The server is not running. It was last seen on ' +
          format_date (r.updated) + '.'
        : 'The server has not run yet.';
    }
    else
    {
      s = 'online';
      text = 'Online';
    }

    state.dataset.state = s;
    state.textContent = text;

    alert.hidden = message === null;
    if (message !== null)
    {
      alert.className = `alert ${level} m-b-sm`;
      alert.textContent = message;
    }

    $('updated').textContent = received !== 0
      ? 'Updated ' + format_clock (received / 1000)
      : '';

    $('version').textContent = r !== null && r.version !== undefined
      ? 'obe v' + r.version
      : 'obe';

    render_uptime ();
  }

  // Show since when the server is running, advancing the uptime locally
  // between the polls.
  //
  function render_uptime ()
  {
    const r = report;

    $('since').textContent = r !== null && r.online
      ? 'Running since ' + format_date (r.started) + ' (' +
        format_uptime (r.uptime + (Date.now () - received) / 1000) + ')'
      : '';
  }

  // Record the report, dropping the samples that fall out of the samples
  // period.
  //
  function record (r)
  {
    const now = Date.now ();
    const online = r !== null && r.online;

    let s = {time: now / 1000};
    for (const m of metrics)
    {
      const v = online ? m.read (r) : null;
      s[m.key] = v !== undefined ? v : null;
    }

    samples.push (s);

    const first = (now - history_period) / 1000;
    while (samples.length !== 0 && samples[0].time < first)
      samples.shift ();
  }

  let poll_timer = null;

  async function poll ()
  {
    clearTimeout (poll_timer);

    try
    {
      // Note that the report is also served (with the 503 status) when the
      // status file cannot be read.
      //
      const r = await fetch ('status', {cache: 'no-store'});
      report = await r.json ();
      received = Date.now ();
    }
    catch (e)
    {
      report = null;
    }

    record (report);
    render_state ();
    render_rows ();
    update_chart ();

    poll_timer = setTimeout (poll, poll_period);
  }

  // Start.
  //

  apply_scheme ();

  document.addEventListener ('DOMContentLoaded', () =>
  {
    render_scheme_picker ();

    for (const b of document.querySelectorAll ('[data-scheme]'))
      b.addEventListener ('click', () => choose_scheme (b.dataset.scheme));

    dark_media.addEventListener ('change', apply_scheme);

    init_tooltips ();
    create_rows ();
    render_rows ();
    create_chart ();

    // Refresh right away, rotating the icon like the PocketBase refresh
    // button.
    //
    const refresh = $('refresh');
    refresh.addEventListener ('click', () =>
    {
      refresh.dataset.rotate = 'true';
      setTimeout (() => refresh.dataset.rotate = 'false', 300);
      poll ();
    });

    let resize_timer = null;
    window.addEventListener ('resize', () =>
    {
      clearTimeout (resize_timer);
      resize_timer = setTimeout (() =>
      {
        if (chart !== null)
          chart.setSize ({width: $('chart').clientWidth,
                          height: chart_height ()});
      }, 100);
    });

    poll ();
    setInterval (() =>
    {
      if (report !== null && report.online)
        render_uptime ();
    }, 1000);
  });
}
