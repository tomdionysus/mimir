//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/admin/events.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "dannan/contract/thread_safety.h"
#include "dannan/contract/time_wait.h"
#include "dannan/json/json.h"
#include "mimir/admin/values.h"
#include "mimir/command/database.h"
#include "mimir/command/info.h"

namespace mimir::admin {

namespace {

namespace json = dannan::json;
using command::Info;
using dannan::admin::Call;
using dannan::admin::Code;
using dannan::contract::Lock;
using dannan::contract::TimePoint;

constexpr std::chrono::seconds between_readings{1};
// A quiet stream says something this often: a reader that has gone is found,
// and a proxy does not cut the stream.
constexpr std::chrono::seconds quiet{15};

uint64_t figure(const Info& info, std::string_view title, std::string_view name) {
  for (const auto& section : info.sections) {
    if (section.title != title) continue;
    for (const auto& [key, value] : section.figures) {
      const auto* number = std::get_if<uint64_t>(&value);
      if (key == name && number) return *number;
    }
  }
  return 0;
}

}  // namespace

class Events::Streams : public std::enable_shared_from_this<Events::Streams> {
 public:
  Streams(command::Database& database, const dannan::contract::TimeSource& time, boost::asio::any_io_executor executor, EventLimits limits)
      : _database(database), _time(time), _executor(std::move(executor)), _limits(limits) {}

  void open(const std::shared_ptr<Call>& call) {
    const std::string subject = call->principal().subject;
    uint64_t id = 0;
    bool first = false;
    std::optional<std::pair<Code, const char*>> refused;
    {
      Lock lock(_mutex);
      const auto theirs = std::count_if(_open.begin(), _open.end(), [&subject](const auto& each) { return each.second.subject == subject; });
      if (_stopped) {
        refused.emplace(Code::unavailable(), "the node is stopping");
      } else if (_open.size() >= _limits.streams || static_cast<size_t>(theirs) >= _limits.per_subject) {
        refused.emplace(Code::rate_limited(), "too many event streams are open");
      } else {
        id = ++_last_id;
        first = _open.empty();
        // Writing until its head has gone.
        _open.emplace(id, Stream{call, subject, true, {}, _time.now()});
      }
    }
    if (refused) {
      call->refuse(refused->first, refused->second);
      return;
    }
    if (first) read();
    dannan::http::Headers headers;
    headers.set(boost::beast::http::field::content_type, "text/event-stream");
    if (!call->begin(dannan::http::Status::ok, std::move(headers), told(id))) gone(id);
  }

  void stop() {
    std::map<uint64_t, Stream> ending;
    {
      Lock lock(_mutex);
      _stopped = true;
      ending.swap(_open);
      if (_next) _next->cancel();
      _next.reset();
    }
    for (auto& [id, stream] : ending) stream.call->end();
  }

 private:
  struct Stream {
    std::shared_ptr<Call> call;
    std::string subject;
    bool writing = false;
    // The last reading it was sent.
    std::string sent;
    TimePoint wrote;
  };
  struct Count {
    uint64_t commands = 0;
    TimePoint at;
  };
  struct Write {
    uint64_t id = 0;
    std::shared_ptr<Call> call;
    std::string piece;
  };

  std::function<void(bool)> told(uint64_t id) {
    return [weak = weak_from_this(), id](bool went) {
      const auto self = weak.lock();
      if (!self) return;
      if (went)
        self->ready(id);
      else
        self->gone(id);
    };
  }

  void gone(uint64_t id) {
    Lock lock(_mutex);
    _open.erase(id);
  }

  void ready(uint64_t id) {
    std::optional<Write> next;
    {
      Lock lock(_mutex);
      const auto found = _open.find(id);
      if (found == _open.end()) return;
      found->second.writing = false;
      next = due(id, found->second);
    }
    if (next) send(std::move(*next));
  }

  // What the stream is to be sent now, if anything, marked as being written.
  std::optional<Write> due(uint64_t id, Stream& stream) DANNAN_REQUIRES(_mutex) {
    if (stream.writing) return std::nullopt;
    const auto now = _time.now();
    std::string piece;
    if (stream.sent != _latest) {
      stream.sent = _latest;
      piece = "event: reading\ndata: " + _latest + "\n\n";
    } else if (now - stream.wrote >= quiet) {
      piece = ": quiet\n\n";
    } else {
      return std::nullopt;
    }
    stream.writing = true;
    stream.wrote = now;
    return Write{id, stream.call, std::move(piece)};
  }

  // Never under the lock: the kit may answer at once.
  void send(Write write) { write.call->write(std::move(write.piece), told(write.id)); }

  // One reading, offered to every stream, and the next a second on. None while
  // no stream is open.
  void read() {
    const auto info = _database.info({"clients", "stats", "persistence"});
    const Count count{figure(info, "Stats", "total_commands_processed"), _time.now()};
    std::vector<Write> writes;
    {
      Lock lock(_mutex);
      // One may still be waiting, from streams that have all gone since.
      if (_next) _next->cancel();
      _next.reset();
      if (_open.empty()) {
        _last.reset();
        return;
      }
      json::value rate(nullptr);
      // Fewer than before: CONFIG RESETSTAT came between.
      if (_last && count.at > _last->at && count.commands >= _last->commands) {
        const std::chrono::duration<double> passed = count.at - _last->at;
        rate = static_cast<uint64_t>(std::llround(static_cast<double>(count.commands - _last->commands) / passed.count()));
      }
      _last = count;
      const auto text = json::to_bytes(json::object{{"operations_per_second", rate},
                                                    {"connected_clients", figure(info, "Clients", "connected_clients")},
                                                    {"blocked_clients", figure(info, "Clients", "blocked_clients")},
                                                    {"catching_up", figure(info, "Persistence", "mimir_catching_up") != 0}});
      _latest.assign(text.begin(), text.end());
      for (auto& [id, stream] : _open)
        if (auto write = due(id, stream)) writes.push_back(std::move(*write));
      _next = dannan::contract::TimeWait::start(_executor, _time, count.at + between_readings, [weak = weak_from_this()] {
        if (const auto self = weak.lock()) self->read();
      });
    }
    for (auto& write : writes) send(std::move(write));
  }

  command::Database& _database;
  const dannan::contract::TimeSource& _time;
  const boost::asio::any_io_executor _executor;
  const EventLimits _limits;
  // Taken alone: never with the database's or a call's.
  dannan::contract::Mutex _mutex;
  std::map<uint64_t, Stream> _open DANNAN_GUARDED_BY(_mutex);
  uint64_t _last_id DANNAN_GUARDED_BY(_mutex) = 0;
  bool _stopped DANNAN_GUARDED_BY(_mutex) = false;
  std::string _latest DANNAN_GUARDED_BY(_mutex);
  std::optional<Count> _last DANNAN_GUARDED_BY(_mutex);
  std::shared_ptr<dannan::contract::TimeWait> _next DANNAN_GUARDED_BY(_mutex);
};

Events::Events(dannan::admin::Api& api, command::Database& database, const dannan::contract::TimeSource& time, boost::asio::any_io_executor executor,
               EventLimits limits)
    : _streams(std::make_shared<Streams>(database, time, std::move(executor), limits)) {
  auto options =
      about("This node's readings as server-sent events, at most one a second and only when they change: commands a second, connections, catching up");
  options.stream = true;
  api.add(
      dannan::http::Verb::get, "/api/v1/events", "mimir:read", [streams = _streams](std::shared_ptr<Call> call) { streams->open(call); }, std::move(options));
}

Events::~Events() { stop(); }

void Events::stop() { _streams->stop(); }

}  // namespace mimir::admin
