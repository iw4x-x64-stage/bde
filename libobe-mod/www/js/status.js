// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

// The status page: the server state, its metrics (current, and the peak and
// average over the range), and the selected one charted over the range:
//
// #/status[?range=<range>][&metric=<metric>]
//
// The current values are polled from the status report (see mod_obe) and
// the history from the API (see api.hxx).

import {h, icon, value, alert, page_header, refresh_button, fetch_json,
        fetch_history, format_date, format_duration, formats,
        show_chart_band, navigate, find_range, default_range, range_picker,
        sample_gap} from './util.js';

import {create_chart, with_gaps} from './chart.js';

const status_period = 2000;  // Milliseconds.
const history_period = 60000; // Milliseconds.

// The metrics, in the order shown, each with how to read its current value
// from the status report of the running server (if it has it) and the
// value from a history sample (see the API).
//
const metrics =
[
  {
    key:     'players',
    name:    'Players online',
    hint:    'The players logged in to the lobby (the most at a time)',
    icon:    'ri-group-line',
    format:  formats.count,
    integer: true,
    live:    (r) => r.players,
    sample:  (s) => s.players
  },
  {
    key:     'connections',
    name:    'Connections',
    hint:    'The open connections, including the clients yet to log in',
    icon:    'ri-links-line',
    format:  formats.count,
    integer: true,
    live:    (r) => r.connections,
    sample:  (s) => s.connections
  },
  {
    key:     'playing',
    name:    'Players in games',
    hint:    'The players in the advertised game sessions',
    icon:    'ri-gamepad-line',
    format:  formats.count,
    integer: true,
    sample:  (s) => s.playing
  },
  {
    key:     'sessions',
    name:    'Game sessions',
    hint:    'The game sessions advertised by their hosts',
    icon:    'ri-stack-line',
    format:  formats.count,
    integer: true,
    sample:  (s) => s.sessions
  },
  {
    key:     'busy',
    name:    'Event loop busy',
    hint:    'The share of the time spent handling events (on average)',
    icon:    'ri-cpu-line',
    format:  formats.percent,
    live:    (r) => r.loop !== undefined ? r.loop.busy / 1e4 : null,
    sample:  (s) => s.loop.busy / 1e4
  },
  {
    key:     'batch',
    name:    'Longest event batch',
    hint:    'The longest an event waited to be handled',
    icon:    'ri-hourglass-line',
    format:  formats.duration,
    live:    (r) => r.loop !== undefined ? r.loop.max : null,
    sample:  (s) => s.loop.max
  },
  {
    key:     'event',
    name:    'Longest event',
    hint:    'The longest an event took to handle',
    icon:    'ri-timer-line',
    format:  formats.duration,
    live:    (r) => r.loop !== undefined ? r.loop.handler : null,
    sample:  (s) => s.loop.handler
  }
];

// The page state, while it is shown.
//
let state = null;

function selection (route)
{
  const p = route.params;

  const range = find_range (p.get ('range'));

  const metric = metrics.find ((m) => m.key === p.get ('metric')) ||
                 metrics[0];

  return {range, metric};
}

function href (range, metric)
{
  const p = new URLSearchParams ();

  if (range !== default_range)
    p.set ('range', range.key);

  if (metric !== metrics[0])
    p.set ('metric', metric.key);

  const q = p.toString ();
  return '#/status' + (q !== '' ? '?' + q : '');
}

// Rendering.
//

function render_state ()
{
  const r = state.report;
  const el = state.el;

  let s, text, message = null, level = null;

  if (state.report_error !== null)
  {
    s = 'unavailable';
    text = 'Unavailable';
    level = 'warning';
    message = 'The status cannot be retrieved: ' + state.report_error +
              '. Check that the web server serves it (see mod_obe).';
  }
  else if (r === null)
  {
    s = 'unknown';
    text = 'Connecting';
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

  if (state.history_error !== null && message === null)
  {
    level = 'warning';
    message = 'The metrics history cannot be retrieved: ' +
              state.history_error + '.';
  }

  el.state.dataset.state = s;
  el.state.textContent = text;

  el.alert.replaceChildren (message !== null ? alert (level, message) : []);

  el.updated.textContent = state.received !== 0
    ? 'Updated ' + format_date (state.received / 1000).slice (11)
    : '';

  el.version.textContent = r !== null && r.version !== undefined
    ? 'obe v' + r.version
    : 'obe';

  render_uptime ();
}

function render_uptime ()
{
  const r = state.report;

  state.el.since.textContent = r !== null && r.online
    ? 'Running since ' + format_date (r.started) + ' (' +
      format_duration (r.uptime + (Date.now () - state.received) / 1000) + ')'
    : '';
}

function render_rows ()
{
  const r = state.report;
  const online = r !== null && r.online;
  const ss = state.history !== null ? state.history.samples : [];

  for (const m of metrics)
  {
    const row = state.el.rows[m.key];
    const vs = ss.map (m.sample);

    // The current value is the live one if the server reports it and the
    // latest sample otherwise (if the server is running).
    //
    let current = null;
    if (online)
    {
      if (m.live !== undefined)
        current = m.live (r);
      else if (vs.length !== 0)
        current = vs[vs.length - 1];
    }

    const peak = vs.length !== 0 ? Math.max (...vs) : null;
    const average = vs.length !== 0
      ? vs.reduce ((a, v) => a + v, 0) / vs.length
      : null;

    row.current.replaceChildren (value (current, m.format));
    row.peak.replaceChildren (value (peak, m.format));
    row.average.replaceChildren (value (average, m.format));

    row.tr.classList.toggle ('active', m === state.metric);
    row.tr.setAttribute ('aria-selected', m === state.metric);
  }
}

function render_chart ()
{
  const hs = state.history;

  if (state.chart === null)
    state.chart = create_chart (state.metric, state.window);

  if (hs !== null)
  {
    const ts = hs.samples.map ((s) => s.time);

    // Break the line where a sample is missing.
    //
    const [xs, ys] = with_gaps (ts,
                                hs.samples.map (state.metric.sample),
                                sample_gap (ts, hs.step));
    state.chart.set (xs, ys);
  }
}

function recreate_chart ()
{
  if (state.chart !== null)
    state.chart.destroy ();

  state.chart = null;
  render_chart ();
}

// Polling.
//

async function poll_status ()
{
  const s = state;
  clearTimeout (s.status_timer);

  try
  {
    s.report = await fetch_json ('status');
    s.report_error = null;
    s.received = Date.now ();
  }
  catch (e)
  {
    s.report = null;
    s.report_error = e.message;
  }

  if (s !== state)
    return;

  render_state ();
  render_rows ();

  s.status_timer = setTimeout (poll_status, status_period);
}

async function poll_history ()
{
  const s = state;
  clearTimeout (s.history_timer);

  try
  {
    const r = await fetch_history (s.range);
    s.history = r.history;
    s.window = r.window;
    s.history_error = null;
  }
  catch (e)
  {
    s.history_error = e.message;
  }

  if (s !== state)
    return;

  render_state ();
  render_rows ();
  recreate_chart ();

  s.history_timer = setTimeout (poll_history, history_period);
}

// Page.
//

function render (route, content, on_scheme_change)
{
  const {range, metric} = selection (route);

  state = {
    range, metric,
    report: null, report_error: null, received: 0,
    history: null, history_error: null,
    window: [Math.floor (Date.now () / 1000) - range.seconds,
             Math.floor (Date.now () / 1000)],
    chart: null,
    status_timer: null, history_timer: null, uptime_timer: null,
    el: {rows: {}}
  };

  state.picker = range_picker ('status-range-dropdown', range,
                               (r) => href (r, state.metric));

  const el = state.el;

  el.state = h ('span', {class: 'label state-label', 'data-state': 'unknown',
                         role: 'status', 'aria-live': 'polite'},
                'Connecting');
  el.updated = h ('span', {class: 'txt-sm txt-hint'});
  el.alert = h ('div');
  el.since = h ('span');
  el.version = h ('span', {class: 'txt', text: 'obe'});

  const rows = metrics.map ((m) =>
  {
    const row = {
      current: h ('td', {class: 'col-value', 'data-name': 'Current'}),
      peak:    h ('td', {class: 'col-value', 'data-name': 'Peak'}),
      average: h ('td', {class: 'col-value', 'data-name': 'Average'})
    };

    row.tr = h ('tr', {
      class: 'handle',
      tabindex: '0',
      onclick: () => navigate (href (state.range, m), true),
      onkeydown: (e) =>
      {
        if (e.key === 'Enter' || e.key === ' ')
        {
          e.preventDefault ();
          navigate (href (state.range, m), true);
        }
      }},
      h ('td', {class: 'col-metric', 'data-name': 'Metric'},
         h ('div', {class: 'inline-flex gap-10'},
            icon (m.icon),
            h ('div', {},
               h ('div', {class: 'content-primary', text: m.name}),
               h ('div', {class: 'content-secondary', text: m.hint})))),
      row.current, row.peak, row.average,
      h ('td', {class: 'col-meta'}, icon ('ri-arrow-right-line')));

    el.rows[m.key] = row;
    return row.tr;
  });

  const th = (i, text, cls = 'col-value') =>
    h ('th', {class: cls},
       h ('div', {class: 'inline-flex gap-5'}, icon (i), h ('span', {text})));

  content.append (
    page_header (['Status'],
                 h ('div', {class: 'inline-flex gap-sm'},
                    refresh_button (() => {poll_status (); poll_history ();}),
                    state.picker.element),
                 h ('div', {class: 'meta m-l-auto inline-flex gap-sm'},
                    el.updated, el.state)),
    el.alert,
    h ('div', {class: 'page-table-wrapper'},
       h ('table', {class: 'status-table responsive-table'},
          h ('thead', {},
             h ('tr', {},
                th ('ri-dashboard-3-line', 'Metric', 'col-metric'),
                th ('ri-pulse-line', 'Current'),
                th ('ri-arrow-up-line', 'Peak'),
                th ('ri-equalizer-line', 'Average'),
                h ('th', {class: 'col-meta'}))),
          h ('tbody', {}, rows))),
    h ('footer', {class: 'page-footer'},
       el.since,
       h ('div', {class: 'credits'},
          h ('a', {class: 'credit-item',
                   href: 'https://github.com/iw4x-x64/obe',
                   target: '_blank', rel: 'noopener noreferrer'},
             icon ('ri-github-line'), el.version))));

  show_chart_band (true);
  on_scheme_change (recreate_chart);

  render_rows ();
  render_chart ();

  poll_status ();
  poll_history ();

  state.uptime_timer = setInterval (() =>
  {
    if (state.report !== null && state.report.online)
      render_uptime ();
  }, 1000);

  return () =>
  {
    clearTimeout (state.status_timer);
    clearTimeout (state.history_timer);
    clearInterval (state.uptime_timer);

    if (state.chart !== null)
      state.chart.destroy ();

    state = null;
  };
}

// Change the range or the charted metric.
//
function update (route)
{
  const {range, metric} = selection (route);

  const range_changed = range !== state.range;

  state.range = range;
  state.metric = metric;

  state.picker.set (range);

  render_rows ();

  if (range_changed)
  {
    state.history = null;
    poll_history ();
  }
  else
    recreate_chart ();
}

export default {render, update};
