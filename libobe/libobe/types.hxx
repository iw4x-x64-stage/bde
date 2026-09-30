// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_TYPES_HXX
#define LIBOBE_TYPES_HXX

#include <array>
#include <vector>
#include <string>
#include <memory>        // unique_ptr, shared_ptr
#include <chrono>
#include <utility>       // pair
#include <cstddef>       // size_t, nullptr_t
#include <cstdint>       // uint{8,16,32,64}_t, int64_t
#include <istream>
#include <ostream>
#include <optional>
#include <filesystem>    // path
#include <functional>    // function, reference_wrapper
#include <string_view>

#include <ios>           // ios_base::failure
#include <exception>     // exception
#include <stdexcept>     // logic_error, invalid_argument, runtime_error
#include <system_error>

namespace obe
{
  // Commonly-used types.
  //
  using std::uint8_t;
  using std::uint16_t;
  using std::uint32_t;
  using std::uint64_t;
  using std::int64_t;

  using std::size_t;
  using std::nullptr_t;

  using std::pair;
  using std::array;
  using std::string;
  using std::string_view;
  using std::function;
  using std::reference_wrapper;

  using std::unique_ptr;
  using std::shared_ptr;
  using std::weak_ptr;

  using std::vector;

  using strings = vector<string>;
  using cstrings = vector<const char*>;

  using std::istream;
  using std::ostream;

  // Exceptions. While <exception> is included, there is no using for
  // std::exception -- use qualified.
  //
  using std::logic_error;
  using std::invalid_argument;
  using std::runtime_error;
  using std::system_error;
  using io_error = std::ios_base::failure;

  using std::generic_category;

  // <optional>
  //
  using std::optional;
  using std::nullopt;

  // <filesystem>
  //
  using std::filesystem::path;

  // <chrono>
  //
  using std::chrono::system_clock;
  using timestamp = system_clock::time_point;
  using duration = system_clock::duration;
}

#endif // LIBOBE_TYPES_HXX
