// (map_channel.h)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>

#include "map_channel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

namespace maptool {

namespace {
constexpr size_t kMostLine = 4u << 20;
constexpr size_t kMostPeers = 8;
}  // namespace

MapChannel::~MapChannel() {
  for (auto& p : peers_) closesocket(p.second.socket);
  if (listen_ != INVALID_SOCKET) closesocket(listen_);
  if (!sessionFile_.empty()) std::remove(sessionFile_.c_str());
}

bool MapChannel::Open(const std::string& sessionFile, std::string* why) {
  auto failed = [why](const std::string& what) {
    *why = what;
    return false;
  };
  WSADATA data;
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return failed("no sockets");
  std::random_device random;  // (the system's own random numbers)
  for (int i = 0; i < 8; ++i) {
    char part[12];
    snprintf(part, sizeof part, "%08x", static_cast<unsigned>(random()));
    key_ += part;
  }
  listen_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listen_ == INVALID_SOCKET) return failed("no socket");
  const BOOL alone = TRUE;
  setsockopt(listen_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&alone), sizeof alone);
  sockaddr_in at = {};
  at.sin_family = AF_INET;
  at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int size = sizeof at;
  u_long noWait = 1;
  if (bind(listen_, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0 || listen(listen_, 4) != 0 ||
      getsockname(listen_, reinterpret_cast<sockaddr*>(&at), &size) != 0 || ioctlsocket(listen_, static_cast<long>(FIONBIO), &noWait) != 0)
    return failed("the port cannot be opened");
  port_ = ntohs(at.sin_port);
  FILE* f = std::fopen(sessionFile.c_str(), "wb");
  if (!f) return failed(sessionFile + " cannot be written");
  std::fprintf(f, "{\"port\":%d,\"key\":\"%s\",\"pid\":%lu}\n", port_, key_.c_str(), GetCurrentProcessId());
  std::fclose(f);
  sessionFile_ = sessionFile;
  return true;
}

bool MapChannel::Take(int id, Peer* peer, MapCommands* commands) {
  for (size_t end; (end = peer->in.find('\n')) != std::string::npos;) {
    const std::string line = peer->in.substr(0, end);
    peer->in.erase(0, end + 1);
    if (line.size() <= key_.size() || line.compare(0, key_.size(), key_) != 0 || line[key_.size()] != ' ') return false;
    render::JsonValue call;
    std::string why;
    const bool read = render::ReadJson(line.substr(key_.size() + 1), &call, &why);
    const double number = call["id"].NumberOr(0);
    const long long callId = std::fabs(number) < 1e15 ? static_cast<long long>(number) : 0;
    // (the answer may come frames later, to a connection that has gone by then)
    Answer answer = [this, id, callId](bool ok, const std::string& json) {
      const auto to = peers_.find(id);
      if (to != peers_.end()) to->second.out += "{\"id\":" + std::to_string(callId) + (ok ? ",\"ok\":true,\"result\":" : ",\"ok\":false,\"error\":") + json + "}\n";
    };
    if (!read) answer(false, Quoted("the line is not JSON: " + why));
    else commands->Run(call["command"].StringOr(""), call["values"], std::move(answer), "channel");
  }
  // (a line begun: the key first, whatever its length so far)
  const size_t begins = std::min(peer->in.size(), key_.size());
  return peer->in.compare(0, begins, key_, 0, begins) == 0 && peer->in.size() <= kMostLine;
}

void MapChannel::Poll(MapCommands* commands, int waitMs) {
  fd_set reads, writes;
  FD_ZERO(&reads);
  FD_ZERO(&writes);
  FD_SET(listen_, &reads);
  for (auto& p : peers_) {
    FD_SET(p.second.socket, &reads);
    if (!p.second.out.empty()) FD_SET(p.second.socket, &writes);
  }
  timeval wait = {waitMs / 1000, (waitMs % 1000) * 1000};
  if (select(0, &reads, &writes, nullptr, &wait) <= 0) return;
  std::vector<int> gone;
  for (auto& p : peers_) {
    bool keep = true;
    if (FD_ISSET(p.second.socket, &reads)) {
      char bytes[65536];
      const int n = recv(p.second.socket, bytes, sizeof bytes, 0);
      if (n > 0) {
        p.second.in.append(bytes, static_cast<size_t>(n));
        keep = Take(p.first, &p.second, commands);
      } else {
        keep = n < 0 && WSAGetLastError() == WSAEWOULDBLOCK;
      }
    }
    if (keep && !p.second.out.empty()) {
      const int n = send(p.second.socket, p.second.out.data(), static_cast<int>(p.second.out.size()), 0);
      if (n > 0) p.second.out.erase(0, static_cast<size_t>(n));
      else keep = WSAGetLastError() == WSAEWOULDBLOCK;
    }
    if (!keep) gone.push_back(p.first);
  }
  for (const int id : gone) {
    closesocket(peers_[id].socket);
    peers_.erase(id);
  }
  if (FD_ISSET(listen_, &reads)) {
    const SOCKET s = accept(listen_, nullptr, nullptr);
    if (s != INVALID_SOCKET) {
      u_long noWait = 1;
      if (peers_.size() >= kMostPeers || ioctlsocket(s, static_cast<long>(FIONBIO), &noWait) != 0) closesocket(s);
      else peers_[next_++] = Peer{s, "", ""};
    }
  }
}

}  // namespace maptool
