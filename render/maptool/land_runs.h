// [landmaker] A generator of whole maps (the terrain tool, a program of its own) started from here: terrain_run, terrain_status and
// terrain_stop. The program and the folder with its settings files are given at the start (--generator, --generator-settings); a
// command names settings and never a path. Every run goes into a folder and under a map name of its own, <work>/generated/<NAME_n>,
// so nothing that is there is ever written over, and the map shown stays until map_open is asked for the new one.
#pragma once
#include <memory>
#include <string>

#include "map_commands.h"

namespace maptool {

class LandRuns {
 public:
  LandRuns(MapCommands* commands, moho::Vfs* vfs, const std::string& work, const std::string& program, const std::string& settings);
  ~LandRuns();  // (a run at work is ended)
  // Mounts the maps of earlier runs that were finished; before MapCommands lists the maps there are.
  static void MountMade(moho::Vfs* vfs, const std::string& work);
  void AddCommands();  // (opens and reads nothing: MapCommands::Add)
  // Once a frame, on the window's thread: a run that has ended is taken in, while no command is at work (a map loading reads the files).
  void Step();

 private:
  struct Run;
  std::string Status(int lines) const;
  bool Begin(const std::string& settings, const std::string& name, const std::string& changes, std::string* why);
  MapCommands* commands_;
  moho::Vfs* vfs_;
  std::string work_, program_, settings_;
  std::shared_ptr<Run> run_;  // the last one
};

}  // namespace maptool
