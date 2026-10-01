// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

// The playlists page: the players in each playlist (current, and the peak
// and average over the range), and the selected one charted:
//
// #/playlists[?range=<range>][&playlist=<playlist>]
//
// The history comes from the API (see api.hxx), which records the most
// players in each playlist over each period that it had any, so a playlist
// missing from a period that the server recorded had none.

import {h, icon, value, alert, page_header, refresh_button, fetch_history,
        formats, show_chart_band, navigate, find_range, default_range,
        range_picker, sample_gap} from './util.js';

import {create_chart, with_gaps} from './chart.js';

const history_period = 60000; // Milliseconds.

let state = null;

function selection (route)
{
  return {range: find_range (route.params.get ('range')),
          playlist: route.params.get ('playlist')};
}

function href (range, playlist)
{
  const p = new URLSearchParams ();

  if (range !== default_range)
    p.set ('range', range.key);

  if (playlist !== null)
    p.set ('playlist', playlist);

  const q = p.toString ();
  return '#/playlists' + (q !== '' ? '?' + q : '');
}

function series (playlist)
{
  return {name: 'Playlist ' + playlist, format: formats.count, integer: true};
}

// Return the playlists in the history, each with its players at every
// sample time (0 if none) and their peak and average.
//
function playlists (hs)
{
  const times = hs.samples.map ((s) => s.time);
  const index = new Map (times.map ((t, i) => [t, i]));

  const r = new Map ();

  for (const p of hs.playlists)
  {
    let l = r.get (p.playlist);
    if (l === undefined)
    {
      l = {playlist: String (p.playlist), players: times.map (() => 0)};
      r.set (p.playlist, l);
    }

    const i = index.get (p.time);
    if (i !== undefined)
      l.players[i] = p.players;
  }

  const ls = [...r.values ()].sort ((a, b) => a.playlist - b.playlist);

  for (const l of ls)
  {
    l.peak = Math.max (...l.players);
    l.average = l.players.reduce ((a, v) => a + v, 0) / l.players.length;
    l.current = l.players[l.players.length - 1];
  }

  return {times, playlists: ls};
}

function render_table ()
{
  const s = state;
  const body = s.el.body;

  if (s.history === null)
    return;

  const {playlists: ls} = playlists (s.history);

  if (ls.length === 0)
  {
    body.replaceChildren (
      h ('tr', {},
         h ('td', {colspan: '99', class: 'txt-center'},
            h ('div', {class: 'sticky-content txt-center txt-hint p-base'},
               h ('div', {class: 'txt-bold',
                          text: 'No players in the playlists.'}),
               h ('div', {text: 'Over the ' +
                                s.range.label.toLowerCase () + '.'})))));
    return;
  }

  if (s.playlist === null || !ls.some ((l) => l.playlist === s.playlist))
    s.playlist = ls[0].playlist;

  body.replaceChildren (...ls.map ((l) =>
  {
    const go = () => navigate (href (s.range, l.playlist), true);

    return h ('tr', {
      class: 'handle' + (l.playlist === s.playlist ? ' active' : ''),
      tabindex: '0',
      'aria-selected': l.playlist === s.playlist,
      onclick: go,
      onkeydown: (e) =>
      {
        if (e.key === 'Enter' || e.key === ' ')
        {
          e.preventDefault ();
          go ();
        }
      }},
      h ('td', {class: 'col-metric', 'data-name': 'Playlist'},
         h ('div', {class: 'inline-flex gap-10'},
            icon ('ri-play-list-2-line'),
            h ('div', {class: 'content-primary',
                       text: 'Playlist ' + l.playlist}))),
      h ('td', {class: 'col-value', 'data-name': 'Current'},
         value (l.current, formats.count)),
      h ('td', {class: 'col-value', 'data-name': 'Peak'},
         value (l.peak, formats.count)),
      h ('td', {class: 'col-value', 'data-name': 'Average'},
         value (l.average, (v) =>
           v.toLocaleString (undefined, {maximumFractionDigits: 1}))),
      h ('td', {class: 'col-meta'}, icon ('ri-arrow-right-line')));
  }));
}

function render_chart ()
{
  const s = state;

  if (s.chart !== null)
    s.chart.destroy ();

  s.chart = create_chart (series (s.playlist !== null ? s.playlist : '-'),
                          s.window);

  if (s.history === null || s.playlist === null)
    return;

  const {times, playlists: ls} = playlists (s.history);
  const l = ls.find ((x) => x.playlist === s.playlist);

  if (l !== undefined)
  {
    const [xs, ys] = with_gaps (times, l.players,
                                sample_gap (times, s.history.step));
    s.chart.set (xs, ys);
  }
}

function render_alert ()
{
  state.el.alert.replaceChildren (
    state.error !== null
      ? alert ('warning',
               'The playlists history cannot be retrieved: ' + state.error +
               '.')
      : []);
}

async function poll ()
{
  const s = state;
  clearTimeout (s.timer);

  try
  {
    const r = await fetch_history (s.range);
    s.history = r.history;
    s.window = r.window;
    s.error = null;
  }
  catch (e)
  {
    s.error = e.message;
  }

  if (s !== state)
    return;

  render_alert ();
  render_table ();
  render_chart ();

  s.timer = setTimeout (poll, history_period);
}

function render (route, content, on_scheme_change)
{
  const {range, playlist} = selection (route);

  const now = Math.floor (Date.now () / 1000);

  state = {
    range, playlist,
    history: null, error: null,
    window: [now - range.seconds, now],
    chart: null, timer: null,
    el: {alert: h ('div'), body: h ('tbody')}
  };

  state.picker = range_picker ('playlists-range-dropdown', range,
                               (r) => href (r, state.playlist));

  const th = (i, text, cls = 'col-value') =>
    h ('th', {class: cls},
       h ('div', {class: 'inline-flex gap-5'}, icon (i), h ('span', {text})));

  content.append (
    page_header (['Playlists'],
                 h ('div', {class: 'inline-flex gap-sm'},
                    refresh_button (poll),
                    state.picker.element)),
    state.el.alert,
    h ('div', {class: 'page-table-wrapper'},
       h ('table', {class: 'status-table responsive-table'},
          h ('thead', {},
             h ('tr', {},
                th ('ri-play-list-2-line', 'Playlist', 'col-metric'),
                th ('ri-pulse-line', 'Current'),
                th ('ri-arrow-up-line', 'Peak'),
                th ('ri-equalizer-line', 'Average'),
                h ('th', {class: 'col-meta'}))),
          state.el.body)),
    h ('footer', {class: 'page-footer'},
       h ('span', {text: 'The most players in each playlist at a time.'})));

  show_chart_band (true);
  on_scheme_change (render_chart);

  render_chart ();
  poll ();

  return () =>
  {
    clearTimeout (state.timer);

    if (state.chart !== null)
      state.chart.destroy ();

    state = null;
  };
}

function update (route)
{
  const {range, playlist} = selection (route);
  const range_changed = range !== state.range;

  state.range = range;
  state.playlist = playlist;
  state.picker.set (range);

  if (range_changed)
  {
    state.history = null;
    poll ();
  }
  else
  {
    render_table ();
    render_chart ();
  }
}

export default {render, update};
