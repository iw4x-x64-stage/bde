// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

'use strict';

// Poll the status report served by mod_obe next to this page (see
// serialize_status_report() for its format) and show it.
//
// Between the polls the uptime is advanced locally, from the time the
// report was received, so that it ticks every second without the server
// being asked that often.

const poll_period = 5000; // Milliseconds.

let report = null;   // The last report or null if the last poll failed.
let received = 0;    // When the last report was received (local time).

const $ = (id) => document.getElementById (id);

// Format a duration in seconds as, for example, 3d 4h 12m or 4m 2s,
// keeping the two most significant units.
//
function format_duration (s)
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

function format_time (s)
{
  return new Date (s * 1000).toLocaleString ();
}

// Format a duration in microseconds as, for example, 250 µs or 2.5 ms.
//
function format_micro (us)
{
  return us < 1000
    ? us + ' µs'
    : (us / 1000).toLocaleString (undefined, {maximumFractionDigits: 1}) +
      ' ms';
}

// Show the load or clear it if unknown (the report is null or offline).
//
function render_load (r)
{
  const known = r !== null && r.online && r.loop !== undefined;

  $('connections').textContent = known
    ? r.connections.toLocaleString ()
    : '–';

  // The busy time is over the last second.
  //
  $('loop-busy').textContent = known
    ? (r.loop.busy / 1e4).toLocaleString (undefined,
                                          {maximumFractionDigits: 1}) + '%'
    : '–';

  $('loop-max').textContent = known ? format_micro (r.loop.max) : '–';
  $('handler-max').textContent = known ? format_micro (r.loop.handler) : '–';
}

function render ()
{
  const state = $('state');

  render_load (report);

  if (report === null)
  {
    state.dataset.state = 'unknown';
    state.textContent = 'Unavailable';
    $('players').textContent = '–';
    $('uptime').textContent = '–';
    $('version').textContent = '–';
    $('updated').textContent = 'The status is unavailable.';
    return;
  }

  $('version').textContent = report.version ?? '–';

  if (report.online)
  {
    const uptime = report.uptime + (Date.now () - received) / 1000;

    state.dataset.state = 'online';
    state.textContent = 'Online';
    $('players').textContent = report.players.toLocaleString ();
    $('uptime').textContent = format_duration (uptime);
    $('updated').textContent =
      'Running since ' + format_time (report.started) + '.';
  }
  else
  {
    state.dataset.state = 'offline';
    state.textContent = 'Offline';
    $('players').textContent = '–';
    $('uptime').textContent = '–';
    $('updated').textContent = report.updated !== undefined
      ? 'Last seen ' + format_time (report.updated) + '.'
      : 'The server has not run yet.';
  }
}

async function poll ()
{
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

  render ();
  setTimeout (poll, poll_period);
}

poll ();
setInterval (() => {if (report !== null && report.online) render ();}, 1000);
