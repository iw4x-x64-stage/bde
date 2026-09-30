// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/mod/mod-status-report.hxx>

#include <libobe/version.hxx>
#include <libobe/web/version.hxx>

#include <libobe/mod/version.hxx>
#include <libobe/mod/status-report.hxx>

using namespace std;
using namespace obe::cli;

// Share the status file mapping with the context exemplar, since it is
// immutable apart from the lazily established mapping, which is guarded.
//
obe::status_report::
status_report (const status_report& r)
    : handler (r),
      options_ (r.initialized_ ? r.options_ : nullptr),
      source_ (r.initialized_ ? r.source_ : nullptr)
{
}

void obe::status_report::
init (scanner& s)
{
  options_ = make_shared<options::status_report> (
    s, unknown_mode::fail, unknown_mode::fail);

  source_ = make_shared<source> ();
  source_->file = path (options_->status ());
}

void obe::status_report::
version ()
{
  HANDLER_DIAG;

  info << "module " << LIBOBE_MOD_VERSION_ID
       << ", libobe " << LIBOBE_VERSION_ID
       << ", libobe-web " << LIBOBE_WEB_VERSION_ID;
}

optional<obe::status> obe::status_report::
read (timestamp now)
{
  HANDLER_DIAG;

  source& src (*source_);

  shared_ptr<const status_file> m;
  {
    lock_guard<std::mutex> l (src.mutex);
    m = src.mapping;
  }

  optional<status> r;

  if (m != nullptr)
    r = read_status (*m);

  if (r && status_online (*r, now))
    return r;

  // Either we have not opened the file yet, or the status is not current,
  // possibly because the file has been replaced. So (re)open it.
  //
  lock_guard<std::mutex> l (src.mutex);

  try
  {
    src.mapping = make_shared<const status_file> (open_status_file (src.file));
    return read_status (*src.mapping);
  }
  catch (const system_error& e)
  {
    l1 ([&]{trace << e.what ();});

    src.mapping = nullptr;
    return nullopt;
  }
}

bool obe::status_report::
handle (request&, response& rs)
{
  timestamp now (system_clock::now ());
  optional<status> s (read (now));

  serialize_status_report (
    rs.content (s ? web::status_ok : web::status_service_unavailable,
                "application/json;charset=utf-8"),
    s,
    now);

  return true;
}
