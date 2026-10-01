// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

// The players page: the players the server has seen, searched and sorted,
// like the PocketBase records, with the details of the selected one in the
// panel, like the PocketBase log details:
//
// #/players[?online][&search=<s>][&sort=<s>]
// #/players/<id>[?...]
//
// Note that the details only tell whether the player is in a game, not the
// session they are in, which includes its security key.

import {$, h, icon, value, alert, page_header, refresh_button, fetch_json,
        formatted_date, format_bytes, format_date, online_label,
        copy_button, init_tooltip, navigate, refresh_counts} from './util.js';

const per_page = 50;
const search_delay = 300; // Milliseconds.

// The columns the list is sortable by, as the API names them.
//
const sorts = ['name', 'first_seen', 'last_seen'];
const default_sort = '-last_seen';

let state = null;

function selection (route)
{
  const p = route.params;

  const sort = p.get ('sort');

  return {
    online: p.has ('online'),
    search: p.get ('search') || '',
    sort: sort !== null && sorts.includes (sort.replace (/^-/, ''))
      ? sort
      : default_sort,
    player: route.path.length > 1 ? route.path[1] : null
  };
}

// The route of the list (or of the player in it).
//
function href (s, player = null)
{
  const p = new URLSearchParams ();

  if (s.online)
    p.set ('online', '');

  if (s.search !== '')
    p.set ('search', s.search);

  if (s.sort !== default_sort)
    p.set ('sort', s.sort);

  const q = p.toString ().replace (/^online=(&|$)/, 'online$1');
  return '#/players' + (player !== null ? '/' + player : '') +
         (q !== '' ? '?' + q : '');
}

// List.
//

async function load (more = false)
{
  const s = state;

  s.loading = true;
  render_more ();

  const page = more ? s.page + 1 : 1;
  const q = new URLSearchParams ({search: s.search, sort: s.sort,
                                  page, per_page});
  if (s.online)
    q.set ('online', '1');

  try
  {
    const r = await fetch_json ('api/players?' + q.toString ());

    if (s !== state)
      return;

    s.items = more ? s.items.concat (r.items) : r.items;
    s.total = r.total;
    s.page = page;
    s.error = null;
  }
  catch (e)
  {
    if (s !== state)
      return;

    s.error = e.message;
  }

  s.loading = false;
  render_list ();
}

function render_more ()
{
  const s = state;

  s.el.more.hidden = s.items.length >= s.total;
  s.el.more_btn.classList.toggle ('loading', s.loading);
  s.el.more_btn.classList.toggle ('transparent', s.loading);
  s.el.more_btn.disabled = s.loading;
}

function render_list ()
{
  const s = state;

  s.el.alert.replaceChildren (
    s.error !== null
      ? alert ('warning', 'The players cannot be retrieved: ' + s.error + '.')
      : []);

  const rows = s.items.map ((p) =>
  {
    const open = () => navigate (href (s, p.id));

    return h ('tr', {
      class: 'handle' + (p.id === s.player ? ' active' : ''),
      tabindex: '0',
      onclick: open,
      onkeydown: (e) =>
      {
        if (e.key === 'Enter')
          open ();
      }},
      h ('td', {class: 'col-field-name-name', 'data-name': 'Player'},
         h ('div', {class: 'content-primary', text: p.name}),
         h ('div', {class: 'content-secondary txt-hint txt-code',
                    text: p.xuid})),
      h ('td', {class: 'col-field-name-status', 'data-name': 'Status'},
         online_label (p.online_since)),
      h ('td', {class: 'col-field-type-date', 'data-name': 'First seen'},
         formatted_date (p.first_seen)),
      h ('td', {class: 'col-field-type-date', 'data-name': 'Last seen'},
         formatted_date (p.last_seen)),
      h ('td', {class: 'col-meta'}, icon ('ri-arrow-right-line')));
  });

  if (rows.length === 0 && !s.loading && s.error === null)
  {
    rows.push (
      h ('tr', {},
         h ('td', {colspan: '99', class: 'txt-center'},
            h ('div', {class: 'sticky-content txt-center txt-hint p-base'},
               h ('div', {class: 'txt-bold',
                          text: s.search !== '' ? 'No players found.'
                                : s.online ? 'No players online.'
                                : 'No players yet.'}),
               s.search !== ''
                 ? h ('div', {text: 'Search by name, id, or xuid.'})
                 : null))));
  }

  s.el.body.replaceChildren (...rows, s.el.more);
  s.el.total.textContent = 'Total: ' + s.total.toLocaleString ();

  render_more ();
}

// The column header, sortable by the column if it has a sort key.
//
function column (i, text, key = null, cls = '')
{
  const s = state;

  if (key === null)
    return h ('th', {class: cls},
              h ('div', {class: 'inline-flex gap-5'},
                 icon (i), h ('span', {text})));

  const desc = s.sort === '-' + key;
  const asc = s.sort === key;

  const toggle = () =>
    navigate (href ({...s, sort: asc ? '-' + key : key}), true);

  return h ('th', {
    class: `sort-handle ${cls}` + (asc ? ' asc' : desc ? ' desc' : ''),
    tabindex: '0',
    'aria-sort': asc ? 'ascending' : desc ? 'descending' : 'none',
    onclick: toggle,
    onkeydown: (e) =>
    {
      if (e.key === 'Enter' || e.key === ' ')
      {
        e.preventDefault ();
        toggle ();
      }
    }},
    h ('div', {class: 'inline-flex gap-5'}, icon (i), h ('span', {text})));
}

function render_head ()
{
  state.el.head.replaceChildren (
    h ('tr', {},
       column ('ri-user-line', 'Player', 'name', 'col-field-name-name'),
       column ('ri-pulse-line', 'Status', null, 'col-field-name-status'),
       column ('ri-calendar-line', 'First seen', 'first_seen',
               'col-field-type-date'),
       column ('ri-time-line', 'Last seen', 'last_seen',
               'col-field-type-date'),
       h ('th', {class: 'col-meta'})));
}

// Details.
//

function section (title, count, content)
{
  return [
    h ('div', {class: 'section-heading m-t-base'},
       h ('span', {class: 'txt-bold', text: title}),
       count !== null ? h ('span', {class: 'label sm', text: count}) : null),
    content
  ];
}

function none (text)
{
  return h ('p', {class: 'txt-hint', text});
}

// A table of the rows, each a list of the cells, with the header.
//
function table (header, rows)
{
  return h ('table', {class: 'responsive-table'},
            h ('thead', {},
               h ('tr', {}, header.map ((t) => h ('th', {text: t})))),
            h ('tbody', {},
               rows.map ((cs) =>
                 h ('tr', {},
                    cs.map ((c, i) =>
                      h ('td', {'data-name': header[i]}, c))))));
}

// A link to the player's details.
//
function player_link (p)
{
  return h ('a', {href: href (state, p.id), text: p.name,
                  title: p.xuid});
}

function details (p)
{
  const kv = (name, v, copy = null) =>
    h ('tr', {},
       h ('th', {class: 'min-width p-r-0', text: name}),
       h ('td', {}, v),
       h ('td', {class: 'col-copy min-width'},
          copy !== null ? copy_button (copy) : null));

  const rec = p.recordings;

  return [
    h ('table', {class: 'responsive-table'},
       h ('tbody', {},
          kv ('name', p.name, p.name),
          kv ('xuid', h ('span', {class: 'txt-code', text: p.xuid}), p.xuid),
          kv ('id', h ('span', {class: 'txt-code', text: p.id}), p.id),
          kv ('status',
              h ('div', {class: 'inline-flex gap-10'},
                 online_label (p.online_since),
                 p.online_since !== null
                   ? h ('span', {class: 'txt-hint',
                                 text: 'since ' +
                                       format_date (p.online_since)})
                   : null)),
          kv ('game',
              p.activity !== null
                ? h ('span', {class: 'label success', text: 'In a game'})
                : value (null)),
          kv ('first seen', formatted_date (p.first_seen)),
          kv ('last seen', formatted_date (p.last_seen)))),

    section ('Friends', p.friends.length,
             p.friends.length !== 0
               ? table (['Name', 'Friendship', 'Status'],
                        p.friends.map ((f) => [
                          player_link (f),
                          f.mutual
                            ? h ('span', {class: 'label success',
                                          text: 'Mutual'})
                            : h ('span', {class: 'label',
                                          text: 'One-sided'}),
                          online_label (f.online_since)]))
               : none ('No friends.')),

    section ('Friend requests',
             p.requests.incoming.length + p.requests.outgoing.length,
             p.requests.incoming.length + p.requests.outgoing.length !== 0
               ? table (['Name', 'Direction'],
                        p.requests.incoming.map ((r) => [
                          player_link (r),
                          h ('span', {class: 'label info',
                                      text: 'Received'})])
                        .concat (p.requests.outgoing.map ((r) => [
                          player_link (r),
                          h ('span', {class: 'label', text: 'Sent'})])))
               : none ('No pending requests.')),

    section ('Invitations', p.invites.length,
             p.invites.length !== 0
               ? table (['From'], p.invites.map ((i) => [player_link (i)]))
               : none ('No invitations to pick up.')),

    section ('Files', p.files.length,
             p.files.length !== 0
               ? table (['Name', 'Size', 'Modified', 'Access'],
                        p.files.map ((f) => [
                          h ('span', {class: 'txt-code', text: f.name}),
                          format_bytes (f.size),
                          formatted_date (f.modified),
                          f.shared
                            ? h ('span', {class: 'label info',
                                          text: 'Shared'})
                            : h ('span', {class: 'label',
                                          text: 'Private'})]))
               : none ('No stored files.')),

    section ('Recordings',
             rec.count !== 0
               ? rec.count.toLocaleString () + ' · ' + format_bytes (rec.size)
               : 0,
             rec.count !== 0
               ? [table (['Map', 'Mode', 'Started', 'Size'],
                         rec.items.map ((r) => [
                           h ('span', {class: 'txt-code', text: r.map}),
                           h ('span', {class: 'txt-code', text: r.gametype}),
                           formatted_date (r.started),
                           format_bytes (r.size)])),
                  rec.items.length < rec.count
                    ? none (`The latest ${rec.items.length} of ` +
                            `${rec.count.toLocaleString ()}.`)
                    : null]
               : none ('No recordings uploaded.'))
  ];
}

function close_details ()
{
  navigate (href (state), true);
}

async function open_details (id)
{
  const m = $('modal');
  const s = state;

  const content = h ('div', {class: 'modal-content'},
                     h ('div', {class: 'block txt-center p-base'},
                        h ('span', {class: 'loader lg'})));

  const close = h ('button', {type: 'button',
                              class: 'btn sm circle transparent m-l-auto',
                              'aria-label': 'Close', onclick: close_details},
                   icon ('ri-close-line'));

  m.replaceChildren (
    h ('header', {class: 'modal-header'},
       h ('h5', {text: 'Player details'}), close),
    content,
    h ('footer', {class: 'modal-footer'},
       h ('button', {type: 'button', class: 'btn transparent',
                     onclick: close_details},
          h ('span', {class: 'txt', text: 'Close'}))));

  m.dataset.modalState = 'open';
  m.focus ();

  let p, error = null;
  try
  {
    p = await fetch_json ('api/players/' + encodeURIComponent (id));
  }
  catch (e)
  {
    error = e.message;
  }

  if (s !== state || s.player !== id)
    return;

  content.replaceChildren (
    ...[error !== null
        ? alert ('warning', 'The player cannot be retrieved: ' + error + '.')
        : details (p)].flat (Infinity).filter ((e) => e !== null));

  for (const e of content.querySelectorAll ('[data-tooltip]'))
    init_tooltip (e);
}

function hide_details ()
{
  const m = $('modal');
  delete m.dataset.modalState;
  m.replaceChildren ();
}

// Page.
//

function render (route, content)
{
  const sel = selection (route);

  state = {
    ...sel,
    items: [], total: 0, page: 0, loading: false, error: null,
    search_timer: null,
    el: {}
  };

  const s = state;
  const el = s.el;

  el.alert = h ('div');
  el.head = h ('thead', {class: 'sticky'});
  el.body = h ('tbody');
  el.total = h ('span');

  el.more_btn = h ('button', {type: 'button',
                              class: 'btn lg secondary load-more-btn',
                              onclick: () => load (true)},
                   h ('span', {class: 'txt', text: 'Load more'}));
  el.more = h ('tr', {hidden: true},
               h ('td', {colspan: '99'}, el.more_btn));

  el.search = h ('input', {
    type: 'text',
    placeholder: 'Search by name, id, or xuid...',
    'aria-label': 'Search',
    value: s.search,
    oninput: () =>
    {
      clearTimeout (s.search_timer);
      s.search_timer = setTimeout (
        () => navigate (href ({...state, search: el.search.value.trim ()}),
                        true),
        search_delay);
    }});

  el.crumb = h ('div', {class: 'breadcrumb-item'});

  content.append (
    page_header ([h ('div', {class: 'breadcrumb-item', text: 'Players'}),
                  el.crumb],
                 h ('div', {class: 'inline-flex gap-sm'},
                    refresh_button (() => {load (); refresh_counts ();}))),
    h ('form', {class: 'fields searchbar m-b-sm',
                onsubmit: (e) => e.preventDefault ()},
       h ('div', {class: 'field addon p-l-10'}, icon ('ri-search-line')),
       h ('div', {class: 'field'}, el.search)),
    el.alert,
    h ('div', {class: 'page-table-wrapper'},
       h ('table', {class: 'players-table responsive-table'},
          el.head, el.body)),
    h ('footer', {class: 'page-footer'}, el.total));

  update_view ();
  load ();

  if (s.player !== null)
    open_details (s.player);

  const keydown = (e) =>
  {
    if (e.key === 'Escape' && state.player !== null)
      close_details ();
  };

  // Close the details when the overlay (outside the panel) is clicked.
  //
  const click = (e) =>
  {
    const m = $('modal');
    if (e.target === m && e.clientX < m.getBoundingClientRect ().left)
      close_details ();
  };

  document.addEventListener ('keydown', keydown);
  $('modal').addEventListener ('click', click);

  return () =>
  {
    clearTimeout (s.search_timer);
    document.removeEventListener ('keydown', keydown);
    $('modal').removeEventListener ('click', click);
    hide_details ();
    state = null;
  };
}

function update_view ()
{
  state.el.crumb.textContent = state.online ? 'Online' : 'All';
  render_head ();
}

function update (route)
{
  const s = state;
  const sel = selection (route);

  const list_changed = sel.online !== s.online ||
                       sel.search !== s.search ||
                       sel.sort !== s.sort;

  const player_changed = sel.player !== s.player;

  Object.assign (s, sel);

  if (s.el.search.value.trim () !== s.search)
    s.el.search.value = s.search;

  if (list_changed)
  {
    update_view ();
    load ();
  }
  else
    render_list ();

  if (player_changed)
  {
    if (s.player !== null)
      open_details (s.player);
    else
      hide_details ();
  }
}

export default {render, update};
