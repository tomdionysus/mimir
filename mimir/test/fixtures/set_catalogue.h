//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <gtest/gtest.h>

#include <boost/asio/post.hpp>
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "dagda/context_v10.h"

namespace mimir::test {

// Dagda's catalogue as the test sets it: one fixed domain and its notices. The
// acts are not for these tests, and fail one that calls them. For tests on one
// thread.
class SetCatalogue final : public dagda::v10::Catalogue {
 public:
  dagda::v10::DomainEntry entry;
  // The last fixed domain asked for.
  mutable std::string asked;
  // Called when a watch begins: what happens before the host looks.
  std::function<void()> watching;
  size_t unwatched = 0;

  // Posts the entry to the watcher, as Dagda does.
  void tell() {
    if (_notice) boost::asio::post(_executor, [notice = _notice, entry = entry] { notice(entry); });
  }

  dagda::v10::DomainEntry look_fixed(const std::string& name) const override {
    asked = name;
    return entry;
  }
  uint64_t watch(boost::asio::any_io_executor executor, std::function<void(dagda::v10::DomainEntry)> notice) override {
    _executor = std::move(executor);
    _notice = std::move(notice);
    if (watching) watching();
    return 1;
  }
  void unwatch(uint64_t) override {
    ++unwatched;
    _notice = nullptr;
  }
  void make(dagda::v10::DomainSettings, std::chrono::milliseconds, boost::asio::any_io_executor, Done) override { ADD_FAILURE() << "make"; }
  dagda::v10::DomainEntry look(const dagda::domain::DomainId&) const override {
    ADD_FAILURE() << "look";
    return {};
  }
  std::vector<dagda::v10::DomainEntry> list() const override {
    ADD_FAILURE() << "list";
    return {};
  }
  void end(const dagda::domain::DomainId&, std::chrono::milliseconds, boost::asio::any_io_executor, Done) override { ADD_FAILURE() << "end"; }

 private:
  boost::asio::any_io_executor _executor;
  std::function<void(dagda::v10::DomainEntry)> _notice;
};

}  // namespace mimir::test
