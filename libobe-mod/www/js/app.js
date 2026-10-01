// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

// The dashboard application: the login, the shell (color scheme, tooltips,
// sidebar), and the router.
//
// The pages are the modules that export page (see below), rendered into the
// content of the shell (and the chart band) for the routes:
//
// #/status                    the server status and metrics history
// #/playlists                 the playlist population history
// #/players[?online][&search] the players, optionally online only
// #/players/<id>              the same with the player details open
//
// The dashboard is only shown to an administrator who has logged in (see
// the authentication API), with the login page shown otherwise: at first,
// after the logout, and once the session ends (which any API request can
// reveal). The route stays as it is meanwhile, so that it is shown after
// the login.
//
// It is built with the PocketBase superuser UI styles (see
// vendor/README.md) and follows its conventions (see util.js).

import {$, h, icon, tooltip, init_tooltip, show_chart_band, refresh_counts,
        parse_route, request, post_form, toast, remove_toasts,
        set_unauthorized_handler} from './util.js';

import * as login from './login.js';

import status from './status.js';
import playlists from './playlists.js';
import players from './players.js';

// Color scheme (see scheme.js).
//

const scheme_key = 'obeColorScheme';
const dark_media = window.matchMedia ('(prefers-color-scheme: dark)');

// Called when the colors change, for the page to redraw what has them
// resolved (such as the chart).
//
let on_scheme_change = null;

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

function apply_scheme ()
{
  const html = document.documentElement;
  const c = chosen_scheme ();
  const s = c !== '' ? c : dark_media.matches ? 'dark' : 'light';

  $('color-scheme-icon').className = s === 'dark' ? 'ri-moon-line'
                                                  : 'ri-sun-line';

  for (const b of document.querySelectorAll ('[data-scheme]'))
    b.classList.toggle ('active', b.dataset.scheme === c);

  if (html.dataset.colorScheme === s)
    return;

  // Like PocketBase, disable the animations for a moment, so that the
  // colors change at once rather than transition one by one.
  //
  html.style.setProperty ('--animationSpeed', '0');
  html.dataset.colorScheme = s;
  setTimeout (() => html.style.removeProperty ('--animationSpeed'), 100);

  if (on_scheme_change !== null)
    on_scheme_change ();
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
}

// Sidebar.
//
// Like PocketBase, below the threshold the sidebar slides out over the page
// with the button before the page breadcrumbs, and slides back in on any
// click outside it or on its items.
//

const sidebar_threshold = 1000; // Pixels.

const sidebar_button = h ('button', {
  type: 'button',
  class: 'btn transparent secondary responsive-sidebar-btn',
  'aria-label': 'Toggle sidebar',
  onclick: (e) =>
  {
    e.stopPropagation ();
    show_sidebar (!$('sidebar').classList.contains ('active'));
  }},
  icon ('ri-menu-2-line'));

function outside_click (e)
{
  if (e.target.closest ('.responsive-close'))
  {
    show_sidebar (false);
    return;
  }

  if (e.target.closest ('.page-sidebar') ||
      e.target.closest ('.app-header') ||
      e.target.closest ('.modal'))
    return;

  e.preventDefault ();
  e.stopImmediatePropagation ();
  show_sidebar (false);
}

function show_sidebar (show)
{
  $('sidebar').classList.toggle ('active', show);

  if (show)
    window.addEventListener ('click', outside_click, true);
  else
    window.removeEventListener ('click', outside_click, true);
}

function responsive_sidebar ()
{
  const responsive = window.innerWidth <= sidebar_threshold;

  $('sidebar').dataset.responsive = responsive;

  if (!responsive)
  {
    show_sidebar (false);
    sidebar_button.remove ();
    return;
  }

  const crumbs = document.querySelector ('#content .page-header .breadcrumbs');
  if (crumbs !== null && sidebar_button.nextSibling !== crumbs)
    crumbs.before (sidebar_button);
}

// Router.
//
// A page is an object with the function that renders it, given the route
// and the content element, and returns the function that cleans up after
// it, if any (stops its timers and so on), and optionally update(), which
// is called instead when the route changes within the page.
//

const pages = {status, playlists, players};

let current = null; // {name, page, cleanup}

function route ()
{
  if (session === null)
    return;

  const r = parse_route ();

  let name = r.path.length !== 0 ? r.path[0] : 'status';
  if (pages[name] === undefined)
  {
    history.replaceState (null, '', '#/status');
    name = 'status';
  }

  // The sidebar item of the route.
  //
  const item = name === 'players' && r.params.has ('online')
    ? 'online'
    : name;

  for (const a of document.querySelectorAll ('.page-sidebar .nav-item'))
    a.classList.toggle ('active', a.dataset.route === item);

  if (current !== null && current.name === name &&
      current.page.update !== undefined)
  {
    current.page.update (r);
    return;
  }

  // Start closing the chart band before the page cleans up (and destroys
  // its chart), for it to slide closed (see show_chart_band()).
  //
  show_chart_band (false);

  if (current !== null && current.cleanup)
    current.cleanup ();

  const content = $('content');
  content.replaceChildren ();
  on_scheme_change = null;

  const page = pages[name];
  current = {name, page, cleanup: null};
  current.cleanup = page.render (r, content, (f) => on_scheme_change = f);

  responsive_sidebar ();
}

// Session.
//

let session = null;       // {email, created, expires}
let counts_timer = null;

// Show the parts of the shell (the dashboard) or the login page.
//
function show_shell (show)
{
  for (const id of ['header', 'chart-band', 'page'])
    $(id).hidden = !show;

  $('login').hidden = show;
}

function show_dashboard (s)
{
  session = s;

  $('administrator').textContent = s.email;
  show_shell (true);

  route ();

  refresh_counts ();
  counts_timer = setInterval (refresh_counts, 30000);
}

// Show the login page, with the email address of the session that has
// ended, if any, filled in, or, if the unverified session is specified,
// at its second factor (see login.js).
//
function show_login (address = '', pending = null)
{
  session = null;

  clearInterval (counts_timer);
  counts_timer = null;

  // Clean up the page (which closes whatever it has open, such as the
  // player details) and forget it, for the route to be shown afresh after
  // the login.
  //
  show_chart_band (false);

  if (current !== null && current.cleanup)
    current.cleanup ();

  current = null;
  on_scheme_change = null;

  $('content').replaceChildren ();

  for (const id of ['logged-user-dropdown', 'color-scheme-dropdown'])
  {
    if ($(id).matches (':popover-open'))
      $(id).hidePopover ();
  }

  show_shell (false);
  login.render ($('login'), (s) => show_dashboard (s), address, pending);
}

// Called when an API request is refused for the lack of a session.
//
function session_ended ()
{
  if (session === null)
    return;

  show_login (session.email);
  toast ('info', 'The session has ended. Please log in again.');
}

async function logout ()
{
  $('logged-user-dropdown').hidePopover ();

  try
  {
    await post_form ('api/auth/logout');
  }
  catch (e)
  {
    // The session cookie stays, but there is no point in retrying.
  }

  remove_toasts ();
  show_login ();
}

// Start.
//

document.body.append (tooltip);

for (const e of document.querySelectorAll ('[data-tooltip]'))
  init_tooltip (e);

for (const b of document.querySelectorAll ('[data-scheme]'))
  b.addEventListener ('click', () => choose_scheme (b.dataset.scheme));

dark_media.addEventListener ('change', apply_scheme);
apply_scheme ();

$('logout').addEventListener ('click', logout);
set_unauthorized_handler (session_ended);

window.addEventListener ('hashchange', route);
window.addEventListener ('resize', responsive_sidebar);

try
{
  const r = await request ('api/auth/session');

  if (r.ok && r.body !== null)
  {
    // The session may be unverified, if the page has been reloaded at the
    // second factor.
    //
    if (r.body.verified)
      show_dashboard (r.body);
    else
      show_login ('', r.body);
  }
  else
  {
    show_login ();

    if (r.status !== 401)
      toast ('error', r.body !== null && r.body.error !== undefined
                      ? `Unable to check the session: ${r.body.error}.`
                      : `Unable to check the session (status ${r.status}).`);
  }
}
catch (e)
{
  show_login ();
  toast ('error', `Unable to check the session: ${e.message}.`);
}
