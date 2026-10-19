// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_RECORDING_SERVICE_HXX
#define OBE_RECORDING_SERVICE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>

#include <obe/http.hxx>

namespace obe
{
  // The recording service (POST /v1/recordings).
  //
  // The IW4x clients that host bots record the matches and upload the
  // recordings for analysis, each compressed with zstd, in the body of a
  // request like this:
  //
  // POST /v1/recordings HTTP/1.1
  // Content-Type: application/octet-stream
  // Content-Encoding: zstd
  // Content-Length: <size>
  // X-IW4x-Map: <map>
  // X-IW4x-Gametype: <gametype>
  // X-IW4x-Started: <Unix time>
  // X-IW4x-Client: <client version>
  // X-IW4x-Xuid: <user id, in decimal>
  //
  // The recording is stored, as sent, in the recordings directory as
  // <xuid>-<started>-<map>-<gametype>-<nonce>.iw4rec.zst (where the map and
  // gametype are reduced to the safe characters), catalogued in the database
  // (see recording), and the service responds with 201 (Created). It is
  // written as a .part file first, which is catalogued and renamed once the
  // recording is complete, and removed if it is not.
  //
  // The client considers the recording refused for good on 4xx (and drops
  // it) and tries again later on anything else. So the service refuses
  // with 400 (Bad Request) if the headers are missing or malformed, 415
  // (Unsupported Media Type) if the encoding is not zstd, 413 (Payload Too
  // Large) if the recording is larger than max_recording_size, and 422
  // (Unprocessable Content) if the body is not a zstd-compressed recording
  // (as told by its magic). And it asks for another try with 507
  // (Insufficient Storage) if storing it would leave less than
  // min_recording_free_space of the filesystem free, and with 500 (Internal
  // Server Error) if unable to store it.
  //
  // Note that the recording is not synced to the disk, since that could
  // stall the server loop for a while, and so the latest ones may be lost
  // if the system crashes.
  //
  // Return the sink to stream the recording to or the response to refuse
  // it with. The sizes of the recordings being received are added up in
  // reserved (and taken off as each is done with), so that the uploads in
  // flight together are held to the room on the filesystem, not each on
  // its own.
  //
  http_body_handling
  start_recording (const path& directory,
                   database&,
                   uint64_t& reserved,
                   const http_request_header&);

  // The largest recording accepted. Of the thousands uploaded so far, the
  // median is 9 MB, the 99th percentile 32 MB and the largest 42 MB, so
  // this leaves room for a match several times as long.
  //
  const uint64_t max_recording_size       = 128ULL << 20;
  const uint64_t min_recording_free_space = 1ULL << 30;

  // The magic that a recording starts with.
  //
  constexpr string_view recording_magic ("IW4XREC\0", 8);
}

#endif // OBE_RECORDING_SERVICE_HXX
