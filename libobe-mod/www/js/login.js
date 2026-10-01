// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

// The login page, like the PocketBase superuser one: the administrator logs
// in with their email address and password (see the authentication API),
// and the dashboard is shown (see app.js) once they have.
//
// Note that the session is kept in a cookie that no script can read, and
// so the only way to tell that the login worked is to ask for the session.

import {h, icon, init_tooltip, toast, remove_toasts, request, post_form}
  from './util.js';

// Describe why the login has failed, the way PocketBase does (and so with
// a period, unlike the API errors).
//
function failure (r)
{
  if (r.status === 400 && r.body !== null &&
      r.body.error === 'invalid login credentials')
    return 'Invalid login credentials.';

  if (r.status === 429)
  {
    const s = r.body !== null ? r.body.retry_after : undefined;
    const m = typeof s === 'number' ? Math.max (1, Math.ceil (s / 60)) : 0;

    return 'Too many failed logins, try again ' +
           (m === 0 ? 'later.' :
            m === 1 ? 'in a minute.' :
                      `in ${m} minutes.`);
  }

  const e = r.body !== null && typeof r.body.error === 'string'
    ? r.body.error
    : `request failed with status ${r.status}`;

  return e.charAt (0).toUpperCase () + e.slice (1) + '.';
}

// Render the page into the container, with the email address filled in, if
// known (say, of the session that has ended), and call on_login with the
// session once logged in.
//
export function render (container, on_login, address = '')
{
  let submitting = false;
  let shown = false; // Whether the password is shown.

  const email = h ('input', {
    id: 'login-email',
    name: 'email',
    type: 'email',
    autocomplete: 'username',
    maxlength: '254',
    required: true
  });

  const password = h ('input', {
    id: 'login-password',
    name: 'password',
    type: 'password',
    autocomplete: 'current-password',
    maxlength: '256',
    required: true
  });

  const show = h ('button', {
    type: 'button',
    tabindex: '-1',
    class: 'btn sm transparent secondary circle',
    'aria-label': 'Show password',
    'data-tooltip': 'Show password',
    'data-tooltip-position': 'right',
    onclick: () =>
    {
      shown = !shown;
      password.type = shown ? 'text' : 'password';
      show.firstChild.className = shown ? 'ri-eye-off-line' : 'ri-eye-line';
      show.dataset.tooltip = shown ? 'Hide password' : 'Show password';
      show.setAttribute ('aria-label', show.dataset.tooltip);
    }},
    icon ('ri-eye-line'));

  init_tooltip (show);

  const submit = h ('button', {type: 'submit', class: 'btn lg block next'},
                    h ('span', {class: 'txt', text: 'Login'}),
                    icon ('ri-arrow-right-line'));

  const busy = (b) =>
  {
    submitting = b;
    submit.disabled = b;
    submit.classList.toggle ('loading', b);
  };

  const login = async () =>
  {
    if (submitting)
      return;

    busy (true);

    try
    {
      const r = await post_form ('api/auth/login', {
        email: email.value,
        password: password.value
      });

      if (!r.ok)
      {
        toast ('error', failure (r));
        password.select ();
        return;
      }

      // Make sure the browser has kept the cookie, which it won't (for
      // one) if the dashboard is not served over HTTPS.
      //
      const s = await request ('api/auth/session');

      if (!s.ok || s.body === null)
      {
        toast ('error',
               s.status === 401
               ? 'The browser has not kept the session. Note that the ' +
                 'dashboard must be served over HTTPS.'
               : failure (s));
        return;
      }

      password.value = '';
      remove_toasts ();
      on_login (s.body);
    }
    catch (e)
    {
      toast ('error', failure ({status: 0, body: {error: e.message}}));
    }
    finally
    {
      busy (false);
    }
  };

  container.replaceChildren (
    h ('header', {class: 'txt-center m-b-base'},
       h ('span', {class: 'logo-txt main-logo-txt', 'aria-hidden': 'true',
                   text: 'obe'}),
       h ('h5', {class: 'm-t-10', text: 'Administrator login'})),

    h ('form', {
      class: 'grid auth-with-password-form',
      onsubmit: (e) =>
      {
        e.preventDefault ();
        login ();
      }},
      h ('div', {class: 'col-12'},
         h ('div', {class: 'field'},
            h ('label', {for: 'login-email', text: 'Email'}),
            email)),

      h ('div', {class: 'col-12'},
         h ('div', {class: 'fields'},
            h ('div', {class: 'field'},
               h ('label', {for: 'login-password', text: 'Password'}),
               password),
            h ('div', {class: 'field addon'}, show)),
         h ('small', {
           class: 'block txt-hint m-t-5',
           text: 'Forgotten your password? Ask the operator to reset it.'
         })),

      h ('div', {class: 'col-12'}, submit)));

  email.value = address;
  (address !== '' ? password : email).focus ();
}
