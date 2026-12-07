// The map tool's command channel: programs of this PC send commands to the running tool.
//
// It listens on 127.0.0.1 alone, at a port the system picks, and takes only lines that begin with the key made anew at each
// start. Port and key stand in session.json of the tool's own folder. One line a command, one line an answer:
//   <key> {"id":1,"command":"view_set","values":{"x":512,"z":512}}
//   {"id":1,"ok":true,"result":{...}}            or  {"id":1,"ok":false,"error":"..."}
// A connection whose first bytes are not the key is closed (a web page's request, a port scan). Everything runs on the thread
// that calls Poll.
#pragma once
#include <cstdint>
#include <map>
#include <string>

#include "map_commands.h"

namespace maptool {

class MapChannel {
 public:
  ~MapChannel();
  bool Open(const std::string& sessionFile, std::string* why);
  // Takes in what has come and sends what waits; waits up to `waitMs` for something to come.
  void Poll(MapCommands* commands, int waitMs);
  int Port() const { return port_; }

 private:
  struct Peer {
    uintptr_t socket;
    std::string in, out;
  };
  bool Take(int id, Peer* peer, MapCommands* commands);  // false: close it
  uintptr_t listen_ = ~static_cast<uintptr_t>(0);
  int port_ = 0, next_ = 1;
  std::string key_, sessionFile_;
  std::map<int, Peer> peers_;
};

}  // namespace maptool
