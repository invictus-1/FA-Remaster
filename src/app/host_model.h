// A check (app/main.cpp, MOHO64_SIMHEAP=2): what a host that has taken every list since the start knows of the world. One
// that only takes the lists of a loaded game must come to know the same (Sim::TellHostAgain).
#pragma once
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "sim/sim.h"
#include "sim/sim_view.h"

namespace moho {

struct HostModel {
  using Place = std::vector<float>;
  std::map<uint32_t, std::vector<std::string>> effects;  // id: its Create, then its Calls (a Set's last value only)
  std::map<uint32_t, std::string> loops;                 // entity: its running sound
  std::map<int, uint32_t> mapGone;                       // the map's props that are gone
  std::map<uint32_t, std::tuple<std::string, std::string, Place>> props;  // those made or changed
  std::map<uint32_t, uint32_t> seen;
  std::map<uint32_t, size_t> poses;

  static std::string Text(const EffectEvent& ev) {
    std::string s = ev.name + " " + ev.blueprint + " " + ev.text + " " + ev.text2 + " " + std::to_string(ev.entity) + " " +
                    std::to_string(ev.bone) + " " + std::to_string(ev.army) + " " + std::to_string(ev.tick);
    for (float f : ev.numbers) s += " " + std::to_string(f);
    return s;
  }
  void Take(Sim& sim) {
    std::vector<EffectEvent> fx;
    EffectEvents(sim, &fx);
    for (const EffectEvent& ev : fx) {
      if (ev.kind == EffectEvent::Destroy) {
        effects.erase(ev.id);
        continue;
      }
      if (ev.name.rfind("CreateLightParticle", 0) == 0) continue;
      std::vector<std::string>& e = effects[ev.id];
      if (ev.kind == EffectEvent::Call && ev.name.rfind("Set", 0) == 0)
        std::erase_if(e, [&](const std::string& s) { return s.rfind(ev.name + " " + ev.blueprint + " " + ev.text + " ", 0) == 0; });
      e.push_back(Text(ev));
    }
    std::vector<SoundEvent> snd;
    SoundEvents(sim, &snd);
    for (const SoundEvent& ev : snd)
      if (ev.kind == SoundEvent::Loop) {
        if (ev.cue.empty() && ev.rumbleCue.empty()) loops.erase(ev.entity);
        else loops[ev.entity] = ev.bank + "/" + ev.cue + " " + ev.rumbleBank + "/" + ev.rumbleCue;
      }
    std::vector<PropEvent> pe;
    PropEvents(sim, &pe);
    for (const PropEvent& ev : pe) {
      if (ev.kind == PropEvent::Destroy) {
        props.erase(ev.id);
        poses.erase(ev.id);
        seen.erase(ev.id);
        if (ev.mapIndex >= 0) mapGone[ev.mapIndex] = ev.id;
        continue;
      }
      Place p(ev.position, ev.position + 3);
      p.insert(p.end(), ev.orientation, ev.orientation + 4);
      p.insert(p.end(), ev.scale, ev.scale + 3);
      p.push_back(ev.drawScale);
      props[ev.id] = {ev.blueprint, ev.mesh, p};
    }
    std::vector<CopiedPose> cp;
    CopiedPoses(sim, &cp);
    for (const CopiedPose& c : cp)
      if (sim.FindEntity(c.ref)) poses[c.entityId] = c.bones.size();
    std::vector<PropSeenView> ps;
    PropsSeen(sim, &ps);
    for (const PropSeenView& v : ps) seen[v.id] = v.armies;
  }
  // "" when the other knows the same, else what differs
  std::string Differs(const HostModel& o) const {
    std::string s;
    if (effects != o.effects) s += " effects";
    if (loops != o.loops) s += " loops";
    if (mapGone != o.mapGone) s += " map props gone";
    if (props != o.props) s += " props";
    if (seen != o.seen) s += " seen sets";
    if (poses != o.poses) s += " poses";
    return s;
  }
  std::string Counts() const {
    return std::to_string(effects.size()) + " effects and decals, " + std::to_string(loops.size()) + " running sounds, " +
           std::to_string(mapGone.size()) + " map props gone, " + std::to_string(props.size()) + " props made or changed, " +
           std::to_string(seen.size()) + " seen sets, " + std::to_string(poses.size()) + " wreck poses";
  }
};

}  // namespace moho
