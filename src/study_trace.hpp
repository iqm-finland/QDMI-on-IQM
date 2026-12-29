/*
 * Copyright (c) 2025 - 2026 IQM Finland Oy
 * All rights reserved.
 *
 * Licensed under the Apache License v2.0 with LLVM Exceptions (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * https://github.com/iqm-finland/QDMI-on-IQM/blob/main/LICENSE
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied. See the
 * License for the specific language governing permissions and limitations under
 * the License.
 *
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#pragma once

#include "nlohmann/json.hpp"
#include "nlohmann/json_fwd.hpp"

#include <array>
#include <bit>
#include <charconv>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>

namespace iqm_study_trace {

/// Return an existing public API path template, omitting host, parameters and
/// identifiers.
const char *Endpoint_template(std::string_view url) noexcept;

inline auto Stream() noexcept -> std::FILE * {
  static auto *output = []() -> std::FILE * {
    const auto *path = std::getenv("QDMI_STUDY_TRACE");
    return path != nullptr && *path != '\0' ? std::fopen(path, "a") : nullptr;
  }();
  return output;
}

/// Hand buffered records to the operating system so that they survive a killed
/// process. Does nothing when tracing is off.
inline void Flush() noexcept {
  if (auto *output = Stream(); output != nullptr) {
    std::fflush(output);
  }
}

/// Postpones the flushes requested on this thread until the outermost scope
/// ends. Declared before the spans of a call, it writes after their records,
/// outside their timed regions.
class FlushScope {
public:
  explicit FlushScope(const bool flush_at_end = false) noexcept {
    auto &current = state();
    ++current.depth;
    current.requested = current.requested || flush_at_end;
  }
  FlushScope(const FlushScope &) = delete;
  auto operator=(const FlushScope &) -> FlushScope & = delete;
  FlushScope(FlushScope &&) = delete;
  auto operator=(FlushScope &&) -> FlushScope & = delete;
  ~FlushScope() {
    if (auto &current = state(); --current.depth == 0 && current.requested) {
      current.requested = false;
      Flush();
    }
  }

  /// Flush now, or when the outermost scope on this thread ends.
  static void request() noexcept {
    if (auto &current = state(); current.depth == 0) {
      Flush();
    } else {
      current.requested = true;
    }
  }

private:
  struct State {
    int depth = 0;
    bool requested = false;
  };
  static auto state() noexcept -> State & {
    thread_local State current;
    return current;
  }
};

inline auto Now() noexcept -> std::int64_t {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

inline auto Handle(const void *pointer) noexcept -> std::uintptr_t {
  return std::bit_cast<std::uintptr_t>(pointer);
}

inline auto Provider_timing(std::string_view remote_id,
                            const nlohmann::json &response) -> nlohmann::json {
  nlohmann::json record{
      {"event", "provider_timing"},
      {"start_ns", Now()},
      {"remote_id", remote_id},
      {"status", response.at("status")},
      {"timeline", nlohmann::json::array()},
  };
  const auto entries = response.find("timeline");
  if (entries != response.end() && entries->is_array()) {
    auto &timeline = record.at("timeline");
    for (const auto &entry : *entries) {
      const auto status = entry.find("status");
      const auto timestamp = entry.find("timestamp");
      if (status == entry.end() || !status->is_string() ||
          timestamp == entry.end() || !timestamp->is_string()) {
        continue;
      }
      nlohmann::json event{{"status", *status}, {"timestamp", *timestamp}};
      if (const auto source = entry.find("source");
          source != entry.end() && source->is_string()) {
        event["source"] = *source;
      }
      timeline.push_back(std::move(event));
    }
  }
  return record;
}

inline auto Thread_id() noexcept {
  thread_local const auto ID =
      std::hash<std::thread::id>{}(std::this_thread::get_id());
  return ID;
}

/// Assemble bounded span and transfer records before taking the stream lock.
class Record {
public:
  void append(std::string_view text) noexcept {
    if (text.empty()) {
      return;
    }
    if (text.size() <= buffer_.size() - used_) {
      used_ += text.copy(buffer_.data() + used_, text.size());
    } else {
      used_ = buffer_.size();
    }
  }

  void append(std::integral auto value) noexcept {
    const auto result = std::to_chars(buffer_.data() + used_,
                                      buffer_.data() + buffer_.size(), value);
    used_ = static_cast<std::size_t>(result.ptr - buffer_.data());
  }

  void add(const auto &...parts) noexcept { (append(parts), ...); }

  void write(std::FILE *output) noexcept {
    add("}\n");
    if (used_ < buffer_.size()) {
      std::fwrite(buffer_.data(), 1, used_, output);
    }
  }

private:
  std::array<char, 512> buffer_{};
  std::size_t used_ = 0;
};

/// Attach byte counts and paired clocks to the exact HTTP attempt.
inline void Transfer(const std::int64_t attempt_start, const int status,
                     const std::int64_t uploaded, const std::int64_t downloaded,
                     std::string_view server_date) noexcept {
  if (server_date.size() > 40 ||
      server_date.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOP"
                                    "QRSTUVWXYZ0123456789 ,:+-") !=
          std::string_view::npos) {
    server_date = "";
  }
  const auto start = Now();
  const auto utc = std::chrono::duration_cast<std::chrono::nanoseconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                       .count();
  Record line;
  line.add(R"({"event":"http_transfer","start_ns":)", start,
           ",\"unix_ns\":", utc, ",\"thread\":", Thread_id(),
           ",\"attempt_start_ns\":", attempt_start, ",\"value\":", status,
           ",\"uploaded_bytes\":", uploaded,
           ",\"downloaded_bytes\":", downloaded, R"(,"server_date":")",
           server_date, "\"");
  line.write(Stream());
}

class Span {
public:
  using Arguments =
      std::initializer_list<std::pair<std::string_view, std::uint64_t>>;
  explicit Span(std::string_view event, const void *session = nullptr,
                const void *job = nullptr, std::ptrdiff_t program_index = -1,
                Arguments arguments = {}) noexcept {
    if (Stream() == nullptr) {
      return;
    }
    line_.emplace();
    line_->add(R"({"event":")", event, R"(","thread":)", Thread_id(),
               ",\"session\":", Handle(session), ",\"job\":", Handle(job),
               ",\"program_index\":", program_index);
    if (arguments.size() != 0) {
      line_->add(",\"arguments\":{");
      std::string_view separator;
      for (const auto &[name, value] : arguments) {
        line_->add(separator, "\"", name, "\":", value);
        separator = ",";
      }
      line_->add("}");
    }
    start_ = Now();
  }

  Span(const Span &) = delete;
  auto operator=(const Span &) -> Span & = delete;
  Span(Span &&) = delete;
  auto operator=(Span &&) -> Span & = delete;
  ~Span() { finish(); }

  [[nodiscard]] std::int64_t start() const noexcept { return start_; }

  void finish(std::int64_t value = 0,
              std::string_view request_url = {}) noexcept {
    if (line_) {
      const auto end = Now();
      line_->add(",\"start_ns\":", start_, ",\"end_ns\":", end,
                 ",\"value\":", value);
      if (!request_url.empty()) {
        line_->add(R"(,"endpoint":")", Endpoint_template(request_url), "\"");
      }
      line_->write(Stream());
      line_.reset();
    }
  }

private:
  std::optional<Record> line_;
  std::int64_t start_ = 0;
};

/// Job IDs and provider timelines can be longer than a fixed span record.
inline void Write_job_event(std::FILE *output, const nlohmann::json &event) {
  auto record = event.dump();
  record.push_back('\n');
  std::fwrite(record.data(), 1, record.size(), output);
  FlushScope::request();
}

inline void Accepted(const void *session, const void *job,
                     std::string_view remote_id) {
  if (auto *output = Stream();
      output != nullptr && !remote_id.empty() &&
      remote_id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQR"
                                  "STUVWXYZ0123456789-_:./") ==
          std::string_view::npos) {
    Write_job_event(output, {
                                {"event", "accepted"},
                                {"start_ns", Now()},
                                {"session", Handle(session)},
                                {"job", Handle(job)},
                                {"remote_id", remote_id},
                            });
  }
}

} // namespace iqm_study_trace
