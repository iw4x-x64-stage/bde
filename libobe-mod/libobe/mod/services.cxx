// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <ap_config.h> // AP_MODULE_DECLARE_DATA

#include <libobe/web/server/apache/service.hxx>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/mod/mod-status-report.hxx>

// Note that the module is loaded with LoadModule obe_module and requests are
// dispatched to it with SetHandler obe.
//
static obe::status_report mod;
web::apache::service AP_MODULE_DECLARE_DATA obe_module ("obe", mod);
