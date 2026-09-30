// file      : libobe/mod/diagnostics.cxx -*- C++ -*-
// license   : MIT; see accompanying LEGAL file

#include <libobe/mod/diagnostics.hxx>

using namespace std;

namespace obe
{
  diag_record::
  ~diag_record () noexcept(false)
  {
    // Don't flush the record if this destructor was called as part of
    // the stack unwinding.
    //
    if (!data_.empty () && uncaught_ == uncaught_exceptions ())
    {
      data_.back ().msg = os_.str (); // Save last message.

      assert (epilogue_ != nullptr);
      (*epilogue_) (move (data_)); // Can throw.
    }
  }
}
