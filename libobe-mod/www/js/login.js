// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

// The login page, like the PocketBase superuser one, in two steps (see the
// authentication API): the administrator enters their email address and
// password, and then a code from their authenticator app or one of their
// recovery codes. If they have yet to enroll their authenticator app, they
// do it in place of the second step, and are then given their recovery
// codes. The dashboard is shown (see app.js) once they have logged in.
//
// Note that the session is kept in a cookie that no script can read, and
// so the only way to tell that a step worked is the response (or asking for
// the session).

import qrcode from '../vendor/qrcode-generator/qrcode.mjs';

import {h, icon, init_tooltip, copy_button, toast, remove_toasts, request,
        post_form} from './util.js';

// Describe why a step has failed, the way PocketBase does (and so with a
// period, unlike the API errors).
//
function failure (r)
{
  if (r.status === 400 && r.body !== null)
  {
    if (r.body.error === 'invalid login credentials')
      return 'Invalid login credentials.';

    if (r.body.error === 'invalid authentication code')
      return 'Invalid authentication code.';
  }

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

// The page frame: the wordmark, the title, and the content.
//
function frame (container, title, ...content)
{
  container.replaceChildren (
    h ('header', {class: 'txt-center m-b-base'},
       h ('span', {class: 'logo-txt main-logo-txt', 'aria-hidden': 'true',
                   text: 'obe'}),
       h ('h5', {class: 'm-t-10', text: title})),
    ...content);
}

// The submit button, which shows that the step is in progress, as
// {element, busy (b)}.
//
function submit_button (label)
{
  const e = h ('button', {type: 'submit', class: 'btn lg block next'},
               h ('span', {class: 'txt', text: label}),
               icon ('ri-arrow-right-line'));

  return {
    element: e,
    busy: (b) =>
    {
      e.disabled = b;
      e.classList.toggle ('loading', b);
    }
  };
}

// Run the step's request, with the button busy meanwhile, and return its
// response, or null if it has failed (having shown why).
//
async function step (button, f)
{
  button.busy (true);

  try
  {
    const r = await f ();

    if (!r.ok)
    {
      toast ('error', failure (r));
      return null;
    }

    return r;
  }
  catch (e)
  {
    toast ('error', failure ({status: 0, body: {error: e.message}}));
    return null;
  }
  finally
  {
    button.busy (false);
  }
}

// The code field (of the TOTP or recovery code), as {element, input}.
//
function code_field (label, recovery)
{
  const input = h ('input', {
    id: 'login-code',
    name: 'code',
    type: 'text',
    autocomplete: 'one-time-code',
    inputmode: recovery ? null : 'numeric',
    maxlength: recovery ? '24' : '6',
    spellcheck: 'false',
    required: true
  });

  return {
    element: h ('div', {class: 'field'},
                h ('label', {for: 'login-code', text: label}),
                input),
    input
  };
}

// The link back to the password step, which ends the unverified session.
//
function back_link (ctx)
{
  return h ('div', {class: 'block m-t-sm txt-center'},
            h ('button', {
              type: 'button',
              class: 'link-hint txt-sm',
              onclick: async () =>
              {
                try
                {
                  await post_form ('api/auth/logout');
                }
                catch (e) {}

                remove_toasts ();
                password_step (ctx, ctx.address);
              }},
              'Back to login'));
}

// Handle the response to a second factor step that says the unverified
// session has ended (say, it has taken too long), returning true if so.
//
function expired (ctx, r)
{
  if (r === null || r.status !== 401)
    return false;

  remove_toasts ();
  password_step (ctx, ctx.address);
  toast ('info', 'The login has expired. Please log in again.');
  return true;
}

// Step 1: the email address and password.
//
function password_step (ctx, address)
{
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

  const submit = submit_button ('Next');

  frame (
    ctx.container,
    'Administrator login',
    h ('form', {
      class: 'grid auth-with-password-form',
      onsubmit: async (e) =>
      {
        e.preventDefault ();

        const r = await step (submit, () => post_form ('api/auth/login', {
          email: email.value,
          password: password.value
        }));

        if (r === null)
        {
          password.select ();
          return;
        }

        // Make sure the browser has kept the cookie, which it won't (for
        // one) if the dashboard is not served over HTTPS.
        //
        const s = await request ('api/auth/session').catch (() => null);

        if (s === null || !s.ok || s.body === null)
        {
          toast ('error',
                 s !== null && s.status === 401
                 ? 'The browser has not kept the session. Note that the ' +
                   'dashboard must be served over HTTPS.'
                 : failure (s !== null ? s : {status: 0, body: null}));
          return;
        }

        password.value = '';
        remove_toasts ();

        ctx.address = s.body.email;
        second_step (ctx, s.body);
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

      h ('div', {class: 'col-12'}, submit.element)));

  email.value = address;
  (address !== '' ? password : email).focus ();
}

// Step 2: the second factor, verifying or enrolling it as the unverified
// session says.
//
function second_step (ctx, session)
{
  if (session.second_factor === 'enroll')
    enroll_step (ctx, session);
  else
    verify_step (ctx, session);
}

function verify_step (ctx, session)
{
  const code = code_field ('Authentication code', true);
  const submit = submit_button ('Login');

  frame (
    ctx.container,
    'Two-factor authentication',
    h ('form', {
      class: 'grid verify-totp-form',
      onsubmit: async (e) =>
      {
        e.preventDefault ();

        const r = await step (submit,
                              () => post_form ('api/auth/totp/verify',
                                               {code: code.input.value}));
        if (r === null)
        {
          code.input.select ();
          return;
        }

        if (expired (ctx, r))
          return;

        const b = r.body;
        remove_toasts ();
        ctx.on_login (b);

        if (b.recovery_codes_left !== undefined && b.recovery_codes_left < 10)
        {
          const n = b.recovery_codes_left;
          toast (n === 0 ? 'error' : 'info',
                 n === 0
                 ? 'You have no recovery codes left. Ask the operator to ' +
                   'reset your second factor for new ones.'
                 : `You have ${n} recovery code${n === 1 ? '' : 's'} left.`,
                 8000);
        }
      }},
      h ('div', {class: 'col-12'},
         h ('div', {class: 'content txt-center'},
            'Enter the code from your authenticator app for ',
            h ('strong', {text: session.email}),
            ', or one of your recovery codes.')),
      h ('div', {class: 'col-12'}, code.element),
      h ('div', {class: 'col-12'}, submit.element, back_link (ctx))));

  code.input.focus ();
}

// Draw the QR code of the text as an SVG element.
//
function qr_svg (text)
{
  const q = qrcode (0, 'M');
  q.addData (text);
  q.make ();

  const n = q.getModuleCount ();
  const quiet = 4; // Modules around the code, as the standard requires.
  const size = n + 2 * quiet;

  let d = '';
  for (let r = 0; r !== n; r++)
  {
    for (let c = 0; c !== n; c++)
    {
      if (q.isDark (r, c))
        d += `M${c + quiet} ${r + quiet}h1v1h-1z`;
    }
  }

  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS (ns, 'svg');
  svg.setAttribute ('viewBox', `0 0 ${size} ${size}`);
  svg.setAttribute ('shape-rendering', 'crispEdges');
  svg.setAttribute ('role', 'img');
  svg.setAttribute ('aria-label', 'QR code of the authenticator app key');

  const bg = document.createElementNS (ns, 'rect');
  bg.setAttribute ('width', size);
  bg.setAttribute ('height', size);
  bg.setAttribute ('fill', '#fff');

  const p = document.createElementNS (ns, 'path');
  p.setAttribute ('d', d);
  p.setAttribute ('fill', '#000');

  svg.append (bg, p);
  return svg;
}

async function enroll_step (ctx, session)
{
  const code = code_field ('Authentication code', false);
  const submit = submit_button ('Confirm');

  // Get the new secret first.
  //
  frame (ctx.container, 'Set up two-factor authentication',
         h ('div', {class: 'block txt-center'},
            h ('span', {class: 'loader lg'})));

  let e;
  try
  {
    e = await request ('api/auth/totp/enroll', {method: 'POST'});
  }
  catch (x)
  {
    e = {status: 0, ok: false, body: {error: x.message}};
  }

  if (expired (ctx, e))
    return;

  if (!e.ok || e.body === null)
  {
    toast ('error', failure (e));
    password_step (ctx, ctx.address);
    return;
  }

  // Show the key in groups of four characters, which is easier to type.
  //
  const key = e.body.secret.match (/.{1,4}/g).join (' ');

  frame (
    ctx.container,
    'Set up two-factor authentication',
    h ('form', {
      class: 'grid enroll-totp-form',
      onsubmit: async (ev) =>
      {
        ev.preventDefault ();

        const r = await step (submit,
                              () => post_form ('api/auth/totp/confirm',
                                               {code: code.input.value}));
        if (r === null)
        {
          code.input.select ();
          return;
        }

        if (expired (ctx, r))
          return;

        remove_toasts ();
        recovery_step (ctx, r.body);
      }},
      h ('div', {class: 'col-12'},
         h ('div', {class: 'content txt-center'},
            'Your account ', h ('strong', {text: session.email}),
            ' needs a second factor. Scan the QR code with your ' +
            'authenticator app (or enter the key in it), and then enter ' +
            'the code it shows.')),
      h ('div', {class: 'col-12'},
         h ('div', {class: 'totp-qr'}, qr_svg (e.body.uri)),
         h ('div', {class: 'totp-key'},
            h ('code', {text: key}),
            copy_button (e.body.secret))),
      h ('div', {class: 'col-12'}, code.element),
      h ('div', {class: 'col-12'}, submit.element, back_link (ctx))));

  code.input.focus ();
}

// Step 3 (after enrolling): the recovery codes, which are shown once.
//
function recovery_step (ctx, session)
{
  const codes = session.recovery_codes;
  const text = codes.join ('\n') + '\n';

  const download = h ('a', {
    class: 'btn sm secondary',
    download: 'obe-recovery-codes.txt',
    href: URL.createObjectURL (new Blob ([text], {type: 'text/plain'}))
  }, icon ('ri-download-line'), h ('span', {class: 'txt', text: 'Download'}));

  const saved = h ('input', {id: 'login-saved', type: 'checkbox'});
  const submit = submit_button ('Continue');
  submit.element.disabled = true;

  saved.addEventListener ('change',
                          () => submit.element.disabled = !saved.checked);

  frame (
    ctx.container,
    'Recovery codes',
    h ('form', {
      class: 'grid recovery-codes-form',
      onsubmit: (e) =>
      {
        e.preventDefault ();

        URL.revokeObjectURL (download.href);
        ctx.on_login (session);
      }},
      h ('div', {class: 'col-12'},
         h ('div', {class: 'content txt-center'},
            'Keep these codes somewhere safe. Each of them can be used ' +
            'once in place of a code from your authenticator app, should ' +
            'you lose it. They will not be shown again.')),
      h ('div', {class: 'col-12'},
         h ('ul', {class: 'recovery-codes'},
            codes.map ((c) => h ('li', {}, h ('code', {text: c})))),
         h ('div', {class: 'recovery-codes-actions'},
            copy_button (text), download)),
      h ('div', {class: 'col-12'},
         h ('div', {class: 'field'},
            saved,
            h ('label', {for: 'login-saved',
                         text: 'I have saved my recovery codes'}))),
      h ('div', {class: 'col-12'}, submit.element)));
}

// Render the page into the container and call on_login with the session
// once logged in. Start with the password, with the email address filled in
// if known (say, of the session that has ended), or, if the unverified
// session is specified, with its second factor.
//
export function render (container, on_login, address = '', session = null)
{
  const ctx = {container, on_login, address};

  if (session !== null)
  {
    ctx.address = session.email;
    second_step (ctx, session);
  }
  else
    password_step (ctx, address);
}
