// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

'use strict';

// Apply the color scheme before the page is first shown, to avoid a flash
// of the other one. It is automatic (following the system), light, or dark,
// as chosen with the header picker (see app.js) and remembered in this
// browser.
//
// Note that this script is loaded synchronously and so is kept to the
// minimum.
//
{
  let s = '';

  try
  {
    s = localStorage.getItem ('obeColorScheme') || '';
  }
  catch (e) {}

  if (s !== 'light' && s !== 'dark')
    s = window.matchMedia ('(prefers-color-scheme: dark)').matches
      ? 'dark'
      : 'light';

  document.documentElement.dataset.colorScheme = s;
}
