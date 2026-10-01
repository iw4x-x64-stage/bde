// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

// The utilities the dashboard pages share (see app.js), following the
// PocketBase conventions: missing values show as N/A, the dates as
// YYYY-MM-DD HH:mm:ss (local time, with UTC below), and so on.

export const $ = (id) => document.getElementById (id);

// DOM.
//

// Create the element with the properties and children. The properties are
// class (className), text (textContent), on<event> (listeners), and the
// attributes otherwise. The children are elements, strings (as text, never
// markup), arrays thereof, and null (skipped).
//
export function h (tag, props = {}, ...children)
{
  const e = document.createElement (tag);

  for (const [k, v] of Object.entries (props))
  {
    if (v === null || v === undefined || v === false)
      continue;

    if (k === 'class')
      e.className = v;
    else if (k === 'text')
      e.textContent = v;
    else if (k.startsWith ('on'))
      e.addEventListener (k.slice (2), v);
    else
      e.setAttribute (k, v === true ? '' : v);
  }

  const add = (c) =>
  {
    if (c === null || c === undefined || c === false)
      return;

    if (Array.isArray (c))
      c.forEach (add);
    else
      e.append (c instanceof Node ? c : String (c));
  };

  children.forEach (add);
  return e;
}

export function icon (name)
{
  return h ('i', {class: name, 'aria-hidden': 'true'});
}

// Formatting.
//

function pad (n, w = 2)
{
  return String (n).padStart (w, '0');
}

// Format the Unix time (in seconds) as YYYY-MM-DD HH:mm:ss, local time or
// UTC (with a Z suffix).
//
export function format_date (s, utc = false)
{
  const d = new Date (s * 1000);
  const g = (f) => utc ? d['getUTC' + f] () : d['get' + f] ();

  return `${g ('FullYear')}-${pad (g ('Month') + 1)}-${pad (g ('Date'))} ` +
         `${pad (g ('Hours'))}:${pad (g ('Minutes'))}:${pad (g ('Seconds'))}` +
         (utc ? 'Z' : '');
}

export function format_clock (s)
{
  const d = new Date (s * 1000);
  return `${pad (d.getHours ())}:${pad (d.getMinutes ())}:` +
         `${pad (d.getSeconds ())}`;
}

// Format a duration in seconds as, for example, 3d 4h or 4m 2s, keeping the
// two most significant units.
//
export function format_duration (s)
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

export function format_bytes (n)
{
  const units = ['B', 'KB', 'MB', 'GB', 'TB'];

  let i = 0;
  while (n >= 1024 && i !== units.length - 1)
  {
    n /= 1024;
    i++;
  }

  return n.toLocaleString (undefined,
                           {maximumFractionDigits: i === 0 ? 0 : 1}) +
         ' ' + units[i];
}

export const formats =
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

// A value or N/A if missing, like PocketBase.
//
export function value (v, format = String)
{
  return v === null || v === undefined
    ? h ('span', {class: 'txt-hint missing-value', text: 'N/A'})
    : format (v);
}

// The date as PocketBase shows it: local time with UTC below.
//
export function formatted_date (s)
{
  if (s === null || s === undefined)
    return value (null);

  return h ('div', {class: 'formatted-date full'},
            h ('span', {class: 'primary-date', text: format_date (s)}),
            h ('span', {class: 'secondary-date',
                        text: format_date (s, true)}));
}

// The label of whether the player is online, like the log levels.
//
export function online_label (since)
{
  return h ('span',
            {class: 'label state-label',
             'data-state': since !== null ? 'online' : 'offline',
             title: since !== null
               ? 'Online since ' + format_date (since)
               : null},
            since !== null ? 'Online' : 'Offline');
}

// A button that copies the text, like the PocketBase one.
//
export function copy_button (text)
{
  const b = h ('button', {
    type: 'button',
    class: 'copy-to-clipboard',
    'aria-label': 'Copy',
    'data-tooltip': 'Copy',
    onclick: async (ev) =>
    {
      ev.stopPropagation ();

      try
      {
        await navigator.clipboard.writeText (text);
        b.classList.add ('active');
        setTimeout (() => b.classList.remove ('active'), 1000);
      }
      catch (e) {}
    }},
    icon ('copy-icon ri-file-copy-line'));

  init_tooltip (b);
  return b;
}

// The refresh button, which rotates its icon like the PocketBase one.
//
export function refresh_button (onclick)
{
  const b = h ('button', {
    type: 'button',
    class: 'btn transparent secondary circle rotate-btn',
    'aria-label': 'Refresh',
    'data-tooltip': 'Refresh',
    'data-tooltip-position': 'right',
    onclick: () =>
    {
      b.dataset.rotate = 'true';
      setTimeout (() => b.dataset.rotate = 'false', 300);
      onclick ();
    }},
    icon ('ri-refresh-line'));

  init_tooltip (b);
  return b;
}

// The page header with the breadcrumbs and the other items.
//
export function page_header (crumbs, ...items)
{
  return h ('header', {class: 'page-header'},
            h ('nav', {class: 'breadcrumbs'},
               crumbs.map ((c) => typeof c === 'string'
                 ? h ('div', {class: 'breadcrumb-item', text: c})
                 : c)),
            items);
}

export function alert (level, message)
{
  return h ('div', {class: `alert ${level} m-b-sm`, role: 'alert'}, message);
}

// Requests.
//
// Note that the session cookie (see the authentication API) goes with each
// request, since they are all to the dashboard's origin.
//

// Called when a request is refused for the lack of a session (see app.js).
//
let on_unauthorized = () => {};

export function set_unauthorized_handler (f)
{
  on_unauthorized = f;
}

// Fetch the response from the path relative to the dashboard and parse its
// JSON content, if any, as {status, ok, body}, throwing Error if the web
// server cannot be reached.
//
export async function request (path, options = {})
{
  let r;
  try
  {
    r = await fetch (path, {cache: 'no-store', ...options});
  }
  catch (e)
  {
    throw new Error ('the web server cannot be reached');
  }

  let body = null;
  try
  {
    body = await r.json ();
  }
  catch (e) {}

  return {status: r.status, ok: r.ok, body};
}

// Post the form fields (an object) to the path, as request() above.
//
export function post_form (path, fields = {})
{
  return request (path, {method: 'POST', body: new URLSearchParams (fields)});
}

// Fetch the JSON from the path relative to the dashboard, throwing Error
// with the reason if unable to (the one the API returns, if any). If the
// request is refused for the lack of a session, call the handler (see
// above) as well.
//
export async function fetch_json (path)
{
  const {status, ok, body} = await request (path);

  if (status === 401)
    on_unauthorized ();

  // Note that the status report comes with the status unavailable (rather
  // than an error) if the server is offline.
  //
  if (!ok && !(path === 'status' && status === 503 &&
               body !== null && body.error === undefined))
    throw new Error (body !== null && body.error !== undefined
                     ? body.error
                     : `request failed with status ${status}`);

  if (body === null)
    throw new Error ('invalid response');

  return body;
}

// Toasts.
//
// The notifications at the bottom of the page, like the PocketBase ones
// (see vendor/pocketbase/toast.css): info, success, or error. They go away
// after a while, unless hovered, or when closed.
//

const toasts = h ('div', {class: 'toasts-container'});

export function toast (type, text, duration = type === 'error' ? 3500 : 3000)
{
  if (!toasts.isConnected)
    document.body.append (toasts);

  // Replace the same toast, if shown.
  //
  for (const t of toasts.children)
  {
    if (t.dataset.text === text)
      t.remove ();
  }

  let timer = null;

  const remove = () =>
  {
    clearTimeout (timer);
    t.classList.add ('removing');
    setTimeout (() => t.remove (), 300);
  };

  const start = () =>
  {
    clearTimeout (timer);
    timer = setTimeout (remove, duration);
  };

  const t = h ('div', {
    class: `toast ${type}`,
    role: type === 'error' ? 'alert' : 'status',
    'data-text': text,
    onmouseover: () => clearTimeout (timer),
    onmouseout: start
  },
  h ('div', {class: 'toast-container'},
     h ('div', {class: 'toast-icon'}),
     h ('div', {class: 'toast-content'},
        text,
        h ('button', {
          type: 'button',
          class: 'm-l-auto btn circle sm transparent secondary toast-remove',
          'aria-label': 'Clear',
          onclick: remove
        }, icon ('ri-close-line')))));

  toasts.prepend (t);
  start ();
}

export function remove_toasts ()
{
  toasts.replaceChildren ();
}

// Tooltips.
//
// Shown for the elements with the data-tooltip attribute, styled and placed
// like the PocketBase ones (see vendor/pocketbase/tooltip.css), below the
// element unless data-tooltip-position says otherwise.
//

export const tooltip = h ('div', {class: 'pb-tooltip', popover: 'manual',
                           'aria-hidden': 'true'});

function show_tooltip (e)
{
  tooltip.textContent = e.dataset.tooltip;
  tooltip.showPopover ();

  const r = e.getBoundingClientRect ();
  const w = tooltip.offsetWidth, ht = tooltip.offsetHeight;
  const gap = 5;

  let left, top;
  switch (e.dataset.tooltipPosition)
  {
  case 'right':
    left = r.right + gap;
    top = r.top + (r.height - ht) / 2;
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
  tooltip.style.top = Math.max (0, Math.min (top, vh - ht)) + 'px';
}

export function init_tooltip (e)
{
  const hide = () => tooltip.hidePopover ();

  e.addEventListener ('mouseenter', () => show_tooltip (e));
  e.addEventListener ('focus', () => show_tooltip (e));
  e.addEventListener ('mouseleave', hide);
  e.addEventListener ('blur', hide);
  e.addEventListener ('click', hide);
}

// The chart band.
//

// Show or hide the chart band, which slides open or closed like the
// PocketBase logs chart (see its pending state in logs.css).
//
export function show_chart_band (show)
{
  $('chart').classList.toggle ('pending', !show);
}

// The sidebar counts, from the summary (see the API).
//

export async function refresh_counts ()
{
  try
  {
    const s = await fetch_json ('api/summary');
    $('known-count').textContent = s.players.known.toLocaleString ();
    $('online-count').textContent = s.players.online.toLocaleString ();
  }
  catch (e)
  {
    $('known-count').textContent = '';
    $('online-count').textContent = '';
  }
}

// Routes.
//

export function parse_route ()
{
  const h = location.hash.replace (/^#\/?/, '');
  const q = h.indexOf ('?');

  const path = (q !== -1 ? h.slice (0, q) : h).split ('/').filter ((s) => s);
  const params = new URLSearchParams (q !== -1 ? h.slice (q + 1) : '');

  return {path, params};
}

// Navigate to the route, replacing the current history entry if requested
// (for the changes that are not worth going back to, such as the search).
//
export function navigate (hash, replace = false)
{
  if (replace)
  {
    history.replaceState (null, '', hash);
    window.dispatchEvent (new HashChangeEvent ('hashchange'));
  }
  else
    location.hash = hash;
}

// History ranges.
//

export const ranges =
[
  {key: '1h',  label: 'Last hour',     seconds: 3600},
  {key: '6h',  label: 'Last 6 hours',  seconds: 3600 * 6},
  {key: '24h', label: 'Last 24 hours', seconds: 86400},
  {key: '7d',  label: 'Last 7 days',   seconds: 86400 * 7},
  {key: '30d', label: 'Last 30 days',  seconds: 86400 * 30},
  {key: '90d', label: 'Last 90 days',  seconds: 86400 * 90}
];

export const default_range = ranges[2];

export function find_range (key)
{
  return ranges.find ((r) => r.key === key) || default_range;
}

// The dropdown that picks the range, linking to the routes that href()
// returns for them, as {element, set (range)}.
//
export function range_picker (id, range, href)
{
  const label = h ('span', {class: 'txt', text: range.label});

  const items = ranges.map ((r) => h ('a', {
    class: 'dropdown-item',
    href: href (r),
    onclick: () => $(id).hidePopover ()
  }, h ('span', {class: 'txt', text: r.label})));

  const set = (range) =>
  {
    label.textContent = range.label;

    ranges.forEach ((r, i) =>
    {
      items[i].classList.toggle ('active', r === range);
      items[i].setAttribute ('href', href (r));
    });
  };

  set (range);

  return {
    element: [
      h ('button', {
        type: 'button',
        class: 'btn sm secondary transparent',
        popovertarget: id
      }, icon ('ri-calendar-line'), label, icon ('ri-arrow-drop-down-line')),

      h ('div', {id, class: 'dropdown sm nowrap', popover: 'auto'}, items)
    ],
    set
  };
}

// The history of the metrics over the range up to now (see the API), with
// the time window to chart it over, as {history, window}.
//
export async function fetch_history (range)
{
  const to = Math.floor (Date.now () / 1000) + 1;
  const from = to - range.seconds;

  return {
    history: await fetch_json (
      `api/metrics?from=${from}&to=${to}&points=720`),
    window: [from, to]
  };
}

// The longest the samples can be apart without one missing between them:
// twice the step or (if it is shorter) the period they are recorded over,
// which is told by how far apart they usually are.
//
export function sample_gap (times, step)
{
  const ds = times.slice (1).map ((t, i) => t - times[i])
                  .sort ((a, b) => a - b);
  const usual = ds.length !== 0 ? ds[Math.floor (ds.length / 2)] : 0;

  return 2 * Math.max (step, usual);
}
