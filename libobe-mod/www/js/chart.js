// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

// The chart in the band above the page: a series over time, drawn with
// uPlot with the options of the PocketBase logs chart (see its logsChart.js)
// except that the series is a line (the samples are momentary values or
// maxima rather than hourly totals) with gaps where there are no samples.

import {$, h, format_date} from './util.js';

// How long the band takes to slide open or closed (see the PocketBase
// --slideAnimationSpeed), in milliseconds.
//
function slide_duration ()
{
  const v = window.getComputedStyle (document.documentElement)
    .getPropertyValue ('--slideAnimationSpeed').trim ();

  return v.endsWith ('ms') ? parseFloat (v) : parseFloat (v) * 1000 || 0;
}

function chart_height ()
{
  return document.body.clientWidth > 600 &&
         document.body.clientHeight >= 720 ? 150 : 100;
}

// The time axis ticks, from a minute to a week apart, and their labels: the
// time and, at a new day, the date below it (as in PocketBase).
//
const time_incrs = [60, 60 * 5, 60 * 15, 60 * 30,
                    3600, 3600 * 3, 3600 * 6, 3600 * 12,
                    86400, 86400 * 2, 86400 * 7];

const time_values = [
  // incr  default         year            month day             hour  min
  // sec   mode
  [86400,  '{MMM} {DD}',   '\n{YYYY}',     null, null,           null, null,
   null,   1],
  [3600,   '{h}{aa}',      '\n{MMM} {DD}', null, '\n{MMM} {DD}', null, null,
   null,   1],
  [60,     '{h}:{mm}{aa}', '\n{MMM} {DD}', null, '\n{MMM} {DD}', null, null,
   null,   1]
];

// Show the value of the sample under the cursor (see the PocketBase logs
// chart tooltip and uPlot's tooltips demo).
//
function tooltip_plugin (series)
{
  let tip = null;

  return {
    hooks: {
      init: (u) =>
      {
        tip = h ('div', {class: 'chart-tooltip hidden'},
                 h ('div', {class: 'content-primary'}),
                 h ('div', {class: 'content-secondary'}));

        u.over.append (tip);
        u.over.addEventListener ('mouseleave',
                                 () => tip.classList.add ('hidden'));
      },
      setCursor: (u) =>
      {
        const i = u.cursor.idx;
        const x = i !== null && i !== undefined ? u.data[0][i] : null;
        const y = x !== null ? u.data[1][i] : null;

        if (x === null || y === null || y === undefined)
        {
          tip.classList.add ('hidden');
          return;
        }

        tip.children[0].textContent = series.format (y);
        tip.children[1].textContent = series.name + ', ' + format_date (x);
        tip.classList.remove ('hidden');

        // Above the point, kept within the chart.
        //
        const left = Math.round (u.valToPos (x, 'x'));
        const top = Math.round (u.valToPos (y, 'y'));
        const w = tip.offsetWidth, ht = tip.offsetHeight;
        const gap = 5;

        tip.style.left =
          Math.max (0, Math.min (left - w / 2, u.over.clientWidth - w)) +
          'px';
        tip.style.top = (top - ht - gap >= 0 ? top - ht - gap
                                             : top + gap) + 'px';
      }
    }
  };
}

// Create the chart of the series ({name, format, integer}) in the chart
// band over the time range ([from, to], Unix times) and return it as
// {set (times, values), destroy ()}.
//
export function create_chart (series, range)
{
  const el = $('chart');

  if (typeof uPlot === 'undefined')
    return {set () {}, destroy () {}};

  const style = window.getComputedStyle (el);
  const color = (v) => style.getPropertyValue (v).trim ();

  const grid_txt = color ('--surfaceTxtHintColor');
  const grid = color ('--surfaceAlt1Color');
  const stroke = color ('--surfaceAlt4Color');
  const fill = color ('--surfaceAlt2Color');

  const line = {show: true, stroke: grid, width: 1};
  const ticks = {show: true, stroke: grid, width: 1, size: 5};

  const opts = {
    width: el.clientWidth,
    height: chart_height (),
    legend: {show: false},
    cursor: {x: false, y: false},
    scales: {
      x: {range: () => range},
      y: {
        range: {
          min: {pad: 0.2, soft: 0, mode: 1},
          max: {pad: 0.2, soft: 0, mode: 2}
        }
      }
    },
    series: [
      {},
      {points: {show: false}, width: 2, fill, stroke, spanGaps: false}
    ],
    axes: [
      {
        show: true,
        size: 35,
        lineGap: 1,
        space: 60,
        stroke: grid_txt,
        incrs: time_incrs,
        values: time_values,
        grid: line,
        ticks
      },
      {
        show: true,
        size: 70,
        stroke: grid_txt,
        values: (u, splits) => splits.map ((v) => series.format (v)),

        // Whole steps for the counts, so that no two labels read the same.
        //
        incrs: series.integer
          ? [1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000]
          : undefined,
        grid: line,
        ticks
      }
    ],
    plugins: [tooltip_plugin (series)]
  };

  el.replaceChildren ();
  el.setAttribute ('aria-label', series.name + ' over time');

  const u = new uPlot (opts, [[], []], el);

  let resize_timer = null;
  const resize = () =>
  {
    clearTimeout (resize_timer);
    resize_timer = setTimeout (
      () => u.setSize ({width: el.clientWidth, height: chart_height ()}),
      100);
  };

  window.addEventListener ('resize', resize);

  return {
    set (times, values)
    {
      u.setData ([times, values]);
    },
    destroy ()
    {
      window.removeEventListener ('resize', resize);
      clearTimeout (resize_timer);

      // If the band is closing, keep the chart until it has slid closed.
      //
      if (el.classList.contains ('pending'))
        setTimeout (() => u.destroy (), slide_duration ());
      else
        u.destroy ();
    }
  };
}

// Return the times and values with a gap (null value) wherever the samples
// are further apart than the step (for example, while the server was not
// running), for the line not to be drawn across.
//
export function with_gaps (times, values, step)
{
  const ts = [], vs = [];

  for (let i = 0; i !== times.length; ++i)
  {
    if (i !== 0 && times[i] - times[i - 1] > step)
    {
      ts.push (times[i - 1] + step);
      vs.push (null);
    }

    ts.push (times[i]);
    vs.push (values[i]);
  }

  return [ts, vs];
}
