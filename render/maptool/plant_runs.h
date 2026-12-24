// [plantmaker] Trees and bushes made from a species' name by a program of its own (tools/terrain/plants, run by Node): plant_list,
// plant_make and plant_stop. The programs are given at the start (--node, --plant-maker, --plant-generator; texconv as for the
// rocks); a command names a species and never a path. A set is made in <work>/plants/making and put into <work>/props, among the
// player's own props, once it is whole: under a name nothing has yet, so nothing that is there is ever written over.
#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "map_commands.h"

namespace maptool {

class OutsideRun;

class PlantRuns {
 public:
  PlantRuns(MapCommands* commands, const std::string& work, const std::string& node, const std::string& maker, const std::string& generator);
  ~PlantRuns();  // (a run at work is ended)
  void AddCommands();  // (opens and reads nothing: MapCommands::Add)
  // Once a frame, on the window's thread: a run that has ended is taken in, while no command is at work.
  void Step();

 private:
  struct Run;
  bool CanMake(std::string* why) const;
  bool Species(std::string* why);  // reads the list of species, or has it made (once)
  bool Begin(const render::JsonValue& v, std::string* why);
  std::string List(const std::string& search, const std::string& kind, int most, int lines);
  MapCommands* commands_;
  std::string work_, node_, maker_, generator_;
  std::vector<std::pair<std::string, std::string>> species_;  // name, kind
  std::unique_ptr<OutsideRun> reading_;                       // the list of species being made
  std::unique_ptr<Run> run_;                                  // the last one
};

}  // namespace maptool
