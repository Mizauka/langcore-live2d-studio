#include "langrig_engine.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>

namespace langrig {

namespace {

using json = nlohmann::json;

bool ParseHexRgb(const std::string& hex, float& r, float& g, float& b) {
  if (hex.size() == 7 && hex[0] == '#') {
    unsigned int val = 0;
    if (sscanf_s(hex.c_str() + 1, "%06x", &val) == 1) {
      r = static_cast<float>((val >> 16) & 0xFF) / 255.0f;
      g = static_cast<float>((val >> 8) & 0xFF) / 255.0f;
      b = static_cast<float>(val & 0xFF) / 255.0f;
      return true;
    }
  }
  return false;
}

bool ReadVec2(const json& obj, const char* key, float& outX, float& outY) {
  if (!obj.contains(key) || !obj[key].is_array() || obj[key].size() < 2) return false;
  if (!obj[key][0].is_number() || !obj[key][1].is_number()) return false;
  outX = obj[key][0].get<float>();
  outY = obj[key][1].get<float>();
  return true;
}

bool ParseGridPose(const json& obj, const char* key, Head9AxisGridPose& out) {
  out = {};
  if (!obj.contains(key) || !obj[key].is_object()) return false;
  const auto& p = obj[key];
  if (!p.contains("dx") || !p.contains("dy") || !p["dx"].is_array() || !p["dy"].is_array()) return false;
  if (p["dx"].size() != 16 || p["dy"].size() != 16) return false;
  for (size_t i = 0; i < 16; ++i) {
    out.dx[i] = p["dx"][i].get<float>();
    out.dy[i] = p["dy"][i].get<float>();
  }
  out.present = true;
  return true;
}

Head9AxisGridSet ParseGridSet(const json& j) {
  Head9AxisGridSet gs;
  if (!j.is_object()) return gs;
  ParseGridPose(j, "center", gs.center);
  ParseGridPose(j, "left", gs.left);
  ParseGridPose(j, "right", gs.right);
  ParseGridPose(j, "up", gs.up);
  ParseGridPose(j, "down", gs.down);
  ParseGridPose(j, "upLeft", gs.upLeft);
  ParseGridPose(j, "upRight", gs.upRight);
  ParseGridPose(j, "downLeft", gs.downLeft);
  ParseGridPose(j, "downRight", gs.downRight);
  return gs;
}

std::optional<AngleOpacityAxisRule> ParseAxisOpacity(const json& j) {
  if (!j.is_object()) return std::nullopt;
  AngleOpacityAxisRule r;
  r.minOpacity = j.value("minOpacity", 0.0f);
  r.maxOpacity = j.value("maxOpacity", 1.0f);
  if (j.contains("fadeInStart") && j["fadeInStart"].is_number()) r.fadeInStart = j["fadeInStart"].get<float>();
  if (j.contains("fadeInEnd") && j["fadeInEnd"].is_number()) r.fadeInEnd = j["fadeInEnd"].get<float>();
  if (j.contains("fadeOutStart") && j["fadeOutStart"].is_number()) r.fadeOutStart = j["fadeOutStart"].get<float>();
  if (j.contains("fadeOutEnd") && j["fadeOutEnd"].is_number()) r.fadeOutEnd = j["fadeOutEnd"].get<float>();
  return r;
}

void ParseHead9AxisObject(const json& h9, RigHead9AxisConfig& out) {
  out = {};
  if (!h9.is_object()) return;
  out.present = true;
  out.parallaxScale = Clamp01(h9.value("parallaxScale", 1.0f));
  if (h9.contains("groups") && h9["groups"].is_object()) {
    for (auto it = h9["groups"].begin(); it != h9["groups"].end(); ++it) {
      if (!it.value().is_object()) continue;
      Head9AxisGroupDeform gd;
      gd.group = it.key();
      gd.gridSet = ParseGridSet(it.value());
      if (it.value().contains("bounds") && it.value()["bounds"].is_object()) {
        const auto& b = it.value()["bounds"];
        gd.bounds = PartRect{b.value("x", 0.0f), b.value("y", 0.0f), b.value("w", 1.0f), b.value("h", 1.0f)};
      }
      if (it.value().contains("exclude") && it.value()["exclude"].is_array()) {
        for (const auto& ex : it.value()["exclude"]) {
          if (ex.is_string()) gd.exclude.push_back(ex.get<std::string>());
        }
      }
      out.groups.push_back(std::move(gd));
    }
  }
  if (h9.contains("parts") && h9["parts"].is_object()) {
    for (auto it = h9["parts"].begin(); it != h9["parts"].end(); ++it) {
      if (!it.value().is_object()) continue;
      out.parts[it.key()] = ParseGridSet(it.value());
    }
  }
}

bool SetJsonDotPath(json& root, const std::string& dotPath, const json& value, std::string* outError) {
  std::vector<std::string> segs;
  std::stringstream ss(dotPath);
  std::string seg;
  while (std::getline(ss, seg, '.')) {
    if (!seg.empty()) segs.push_back(seg);
  }
  if (segs.empty()) {
    if (outError) *outError = "EMPTY_DOT_PATH";
    return false;
  }
  json* cur = &root;
  for (size_t i = 0; i + 1 < segs.size(); ++i) {
    const auto& s = segs[i];
    if (cur->is_array()) {
      bool found = false;
      for (auto& item : *cur) {
        if (item.is_object() && item.value("id", "") == s) {
          cur = &item;
          found = true;
          break;
        }
      }
      if (!found) {
        try {
          size_t idx = std::stoul(s);
          if (idx < cur->size()) {
            cur = &(*cur)[idx];
            found = true;
          }
        } catch (...) {
        }
      }
      if (!found) {
        if (outError) *outError = "ARRAY_SEGMENT_NOT_FOUND:" + s;
        return false;
      }
    } else if (cur->is_object()) {
      if (!cur->contains(s) || (!(*cur)[s].is_object() && !(*cur)[s].is_array())) {
        (*cur)[s] = json::object();
      }
      cur = &(*cur)[s];
    } else {
      if (outError) *outError = "NON_CONTAINER_SEGMENT:" + s;
      return false;
    }
  }
  const auto& last = segs.back();
  if (cur->is_array()) {
    try {
      size_t idx = std::stoul(last);
      if (idx >= cur->size()) {
        if (outError) *outError = "INDEX_OUT_OF_RANGE";
        return false;
      }
      (*cur)[idx] = value;
      return true;
    } catch (...) {
      if (outError) *outError = "INVALID_ARRAY_INDEX";
      return false;
    }
  }
  if (!cur->is_object()) {
    if (outError) *outError = "TARGET_NOT_OBJECT";
    return false;
  }
  (*cur)[last] = value;
  return true;
}

}  // namespace

bool LangRigEngine::ParseRigJsonIntoManifest(
    const json& j,
    const std::filesystem::path& baseDir,
    RigManifest& out,
    std::string* outError) {
  out = {};
  if (!j.is_object()) {
    if (outError) *outError = "ROOT_NOT_OBJECT";
    return false;
  }

  out.format = j.value("format", "langcore-rig");
  out.version = j.value("version", "1.0.0");

  if (j.contains("meta") && j["meta"].is_object()) {
    const auto& m = j["meta"];
    out.id = m.value("id", "model");
    out.modelName = m.value("name", out.id);
    out.rigVersion = m.value("rigVersion", "1.0.0");
  } else {
    out.id = "model";
    out.modelName = j.value("modelName", "LangRig Model");
    out.rigVersion = j.value("version", "1.0.0");
  }

  if (j.contains("canvas") && j["canvas"].is_object()) {
    out.canvasWidth = j["canvas"].value("width", 996.0f);
    out.canvasHeight = j["canvas"].value("height", 1328.0f);
  } else {
    out.canvasWidth = j.value("canvasWidth", 996.0f);
    out.canvasHeight = j.value("canvasHeight", 1328.0f);
  }

  const json& anchorsObj = j.contains("anchors") && j["anchors"].is_object() ? j["anchors"] : j;
  ReadVec2(anchorsObj, "headPivot", out.headPivotX, out.headPivotY);
  ReadVec2(anchorsObj, "neckPivot", out.neckPivotX, out.neckPivotY);
  ReadVec2(anchorsObj, "eyeLCenter", out.eyeLCenterX, out.eyeLCenterY);
  ReadVec2(anchorsObj, "eyeRCenter", out.eyeRCenterX, out.eyeRCenterY);
  ReadVec2(anchorsObj, "mouthCenter", out.mouthCenterX, out.mouthCenterY);

  if (anchorsObj.contains("bust") && anchorsObj["bust"].is_object()) {
    const auto& b = anchorsObj["bust"];
    BustConfig bc;
    if (ReadVec2(b, "left", bc.leftX, bc.leftY) &&
        ReadVec2(b, "right", bc.rightX, bc.rightY) &&
        ReadVec2(b, "radius", bc.radiusX, bc.radiusY)) {
      bc.amount = b.value("amount", 0.0f);
      out.bust = bc;
    }
  }

  if (anchorsObj.contains("faceTurn") && anchorsObj["faceTurn"].is_object()) {
    const auto& ft = anchorsObj["faceTurn"];
    FaceTurnConfig fc;
    fc.chinHeight = ft.value("chinHeight", 1.0f);
    fc.hasNeckJoin = ReadVec2(ft, "neckJoin", fc.neckJoinX, fc.neckJoinY);
    out.faceTurn = fc;
  }

  if (anchorsObj.contains("expressionAxes") && anchorsObj["expressionAxes"].is_object()) {
    const auto& ea = anchorsObj["expressionAxes"];
    ExpressionAxesConfig eac;
    eac.closedMouthDeg = ea.value("closedMouth", 0.0f);
    eac.openMouthDeg = ea.value("openMouth", 0.0f);
    out.expressionAxes = eac;
  }

  if (j.contains("render") && j["render"].is_object()) {
    const auto& r = j["render"];
    if (r.contains("bangsShadow") && r["bangsShadow"].is_object()) {
      out.render.bangsShadowAlpha = r["bangsShadow"].value("alpha", 0.16f);
      out.render.bangsShadowOffsetY = r["bangsShadow"].value("offsetY", 7.0f);
    }
    if (r.contains("collarTop") && r["collarTop"].is_number()) {
      out.render.collarTop = r["collarTop"].get<float>();
    }
    out.render.lashBend = r.value("lashBend", true);
    out.render.mouthBend = r.value("mouthBend", true);
    out.render.mouthLine = r.value("mouthLine", false);
    if (r.contains("eyeGaze") && r["eyeGaze"].is_object()) {
      const auto& eg = r["eyeGaze"];
      EyeGazeConfig g;
      g.irisX = eg.value("irisX", g.irisX);
      g.irisUpY = eg.value("irisUpY", g.irisUpY);
      g.irisDownY = eg.value("irisDownY", g.irisDownY);
      g.pupilX = eg.value("pupilX", g.pupilX);
      g.pupilUpY = eg.value("pupilUpY", g.pupilUpY);
      g.pupilDownY = eg.value("pupilDownY", g.pupilDownY);
      g.highlightMainX = eg.value("highlightMainX", g.highlightMainX);
      g.highlightMainY = eg.value("highlightMainY", g.highlightMainY);
      g.highlightSubX = eg.value("highlightSubX", g.highlightSubX);
      g.highlightSubY = eg.value("highlightSubY", g.highlightSubY);
      out.render.eyeGaze = g;
    }
  }

  if (j.contains("kinematics") && j["kinematics"].is_object()) {
    const auto& k = j["kinematics"];
    if (k.contains("neck") && k["neck"].is_object()) {
      const auto& n = k["neck"];
      out.kinematics.neck.rollFollow = ClampF(n.value("rollFollow", 0.08f), 0.0f, 0.6f);
      out.kinematics.neck.overTabRoll = ClampF(n.value("overTabRoll", 0.12f), 0.0f, 0.6f);
      out.kinematics.neck.followX = ClampF(n.value("followX", 0.025f), 0.0f, 0.15f);
      out.kinematics.neck.uprightOnBodyRoll = Clamp01(n.value("uprightOnBodyRoll", 1.0f));
      out.kinematics.neck.pitchLengthScale = ClampF(n.value("pitchLengthScale", 0.08f), 0.0f, 0.3f);
      out.kinematics.neck.collarPinned = n.value("collarPinned", out.render.collarTop.has_value());
    }
    if (k.contains("head") && k["head"].is_object()) {
      const auto& h = k["head"];
      out.kinematics.head.skull3D = h.value("skull3D", out.faceTurn.has_value());
      out.kinematics.head.turnRad = ClampF(h.value("turnRad", 0.66f), 0.2f, 1.2f);
      out.kinematics.head.turnSqueeze = ClampF(h.value("turnSqueeze", 0.717f), 0.4f, 1.0f);
      out.kinematics.head.rollScale = ClampF(h.value("rollScale", 0.65f), 0.2f, 1.2f);
      out.kinematics.head.chinLockStrength = Clamp01(h.value("chinLockStrength", 0.68f));
      out.kinematics.head.chinLockStartV = ClampF(h.value("chinLockStartV", 0.58f), 0.2f, 0.9f);
      out.kinematics.head.noseProfileShadow = h.value("noseProfileShadow", true);
      out.kinematics.head.faceTurnPlaneShade = h.value("faceTurnPlaneShade", true);
    }
    if (k.contains("hair") && k["hair"].is_object()) {
      const auto& h = k["hair"];
      out.kinematics.hair.backGravityRelax = Clamp01(h.value("backGravityRelax", 0.80f));
      out.kinematics.hair.sideGravityRelax = Clamp01(h.value("sideGravityRelax", 0.58f));
      out.kinematics.hair.chestDarkConstantWidth = h.value("chestDarkConstantWidth", true);
    }
    if (k.contains("mouth") && k["mouth"].is_object()) {
      const auto& m = k["mouth"];
      out.kinematics.mouth.continuousBend = m.value("mode", "continuous-bend") != "classic";
      out.kinematics.mouth.noTeeth = m.value("noTeeth", true);
      out.kinematics.mouth.tongueOutMinOpen = ClampF(m.value("tongueOutMinOpen", 0.30f), 0.0f, 0.8f);
    }
    if (k.contains("eyes") && k["eyes"].is_object()) {
      const auto& e = k["eyes"];
      out.kinematics.eyes.lashBend = e.value("lashBend", out.render.lashBend);
      out.kinematics.eyes.overBangsLashAlpha = Clamp01(e.value("overBangsLashAlpha", 0.28f));
      out.kinematics.eyes.overBangsBrowAlpha = Clamp01(e.value("overBangsBrowAlpha", 0.68f));
    }
  }

  if (j.contains("physics") && j["physics"].is_object()) {
    const auto& ph = j["physics"];
    if (ph.contains("defaults") && ph["defaults"].is_object()) {
      const auto& d = ph["defaults"];
      out.physics.defaults.enabled = d.value("enabled", true);
      out.physics.defaults.hairStiffness = d.value("hairStiffness", 1.0f);
      out.physics.defaults.hairDamping = d.value("hairDamping", 0.72f);
      out.physics.defaults.eyeJellyIntensity = d.value("eyeJellyIntensity", 1.0f);
      out.physics.defaults.clothIntensity = d.value("clothIntensity", 1.15f);
      out.physics.defaults.earBounce = d.value("earBounce", 1.1f);
      out.physics.defaults.bustIntensity = d.value("bustIntensity", 1.0f);
      out.physics.defaults.bustSoftness = d.value("bustSoftness", 1.0f);
      out.physics.defaults.breathEnabled = d.value("breathEnabled", true);
      out.physics.defaults.breathSpeed = d.value("breathSpeed", 1.0f);
      out.physics.defaults.breathAmp = d.value("breathAmp", 1.0f);
      out.physics.defaults.autoBlink = d.value("autoBlink", true);
      out.physics.defaults.blinkInterval = d.value("blinkInterval", 3.4f);
      out.physics.defaults.ledPulse = d.value("ledPulse", true);
    }
    if (ph.contains("softLimits") && ph["softLimits"].is_object()) {
      const auto& sl = ph["softLimits"];
      out.physics.softLimits.outKnee = sl.value("outKnee", 0.70f);
      out.physics.softLimits.outLimit = sl.value("outLimit", 1.25f);
      out.physics.softLimits.brakeStart = sl.value("brakeStart", 0.52f);
      out.physics.softLimits.brakeEnd = sl.value("brakeEnd", 1.18f);
      out.physics.softLimits.springKnee = sl.value("springKnee", 0.84f);
    }
    if (ph.contains("chains") && ph["chains"].is_object()) {
      for (auto it = ph["chains"].begin(); it != ph["chains"].end(); ++it) {
        if (!it.value().is_object()) continue;
        PhysicsChainSpec cs;
        if (it.value().contains("nodes") && it.value()["nodes"].is_array()) {
          for (const auto& n : it.value()["nodes"]) {
            if (!n.is_object()) continue;
            cs.nodes.push_back({
                n.value("length", 1.0f),
                n.value("reaction", 1.0f),
                n.value("damping", 5.0f),
                n.value("stiffness", 40.0f),
                n.value("scale", 1.0f),
            });
          }
        }
        if (it.value().contains("asymmetry") && it.value()["asymmetry"].is_object()) {
          const auto& a = it.value()["asymmetry"];
          cs.asymmetry.enabled = true;
          cs.asymmetry.outwardSign = a.value("outwardSign", 1.0f);
          cs.asymmetry.inwardKnee = a.value("inwardKnee", 0.16f);
          cs.asymmetry.inwardSpan = a.value("inwardSpan", 0.14f);
          cs.asymmetry.approachStart = a.value("approachStart", 0.45f);
        }
        if (!cs.nodes.empty()) {
          out.physics.chains[it.key()] = std::move(cs);
        }
      }
    }
  }

  if (j.contains("expressions") && j["expressions"].is_array()) {
    for (const auto& ex : j["expressions"]) {
      if (!ex.is_object() || !ex.contains("id")) continue;
      ExpressionPreset ep;
      ep.id = ex.value("id", "");
      ep.name = ex.value("name", ep.id);
      ep.nameZh = ex.value("nameZh", ep.name);
      if (ex.contains("params") && ex["params"].is_object()) {
        for (auto it = ex["params"].begin(); it != ex["params"].end(); ++it) {
          if (!it.value().is_number()) continue;
          if (auto pid = ParamIdFromName(it.key())) {
            ep.params[*pid] = it.value().get<float>();
          }
        }
      }
      if (ex.contains("partVisibility") && ex["partVisibility"].is_object()) {
        for (auto it = ex["partVisibility"].begin(); it != ex["partVisibility"].end(); ++it) {
          if (it.value().is_boolean()) ep.partVisibility[it.key()] = it.value().get<bool>();
        }
      }
      out.expressions.push_back(std::move(ep));
    }
  }

  // Source PSD artwork file (standard human-editable LangRig v1 format)
  if (j.contains("sourcePsd") && j["sourcePsd"].is_string()) {
    out.sourcePsd = j["sourcePsd"].get<std::string>();
  }

  // Head 9-axis (external ref or inline)
  if (j.contains("head9AxisRef") && j["head9AxisRef"].is_string()) {
    out.head9AxisRef = j["head9AxisRef"].get<std::string>();
    if (!out.head9AxisRef.empty()) {
      const auto h9Path = baseDir / std::filesystem::u8path(out.head9AxisRef);
      std::ifstream h9File(h9Path, std::ios::binary);
      if (h9File) {
        json h9Json = json::parse(h9File, nullptr, false);
        if (!h9Json.is_discarded()) {
          ParseHead9AxisObject(h9Json, out.head9Axis);
        }
      }
    }
  } else if (j.contains("head9Axis") && j["head9Axis"].is_object()) {
    ParseHead9AxisObject(j["head9Axis"], out.head9Axis);
  }

  if (!j.contains("parts") || !j["parts"].is_array() || j["parts"].empty()) {
    if (outError) *outError = "PARTS_ARRAY_MISSING_OR_EMPTY";
    return false;
  }

  for (const auto& pj : j["parts"]) {
    if (!pj.is_object()) continue;
    PartMeta pm;
    pm.id = pj.value("id", "");
    pm.name = pj.value("name", pm.id);
    pm.nameZh = pj.value("nameZh", pm.name);
    pm.group = pj.value("group", "body");
    pm.src = pj.value("src", "");
    pm.layer = pj.value("layer", pm.id);
    pm.attach = pj.value("attach", "");
    pm.zIndex = pj.value("zIndex", 0.0f);
    ReadVec2(pj, "pivot", pm.pivotX, pm.pivotY);
    if (pj.contains("bounds") && pj["bounds"].is_object()) {
      const auto& b = pj["bounds"];
      pm.bounds = {b.value("x", 0.0f), b.value("y", 0.0f), b.value("w", 1.0f), b.value("h", 1.0f)};
    }
    pm.meshCols = std::max(1, pj.value("meshCols", 4));
    pm.meshRows = std::max(1, pj.value("meshRows", 4));
    pm.visible = pj.value("visible", true);
    pm.opacity = NormalizeManifestPartOpacity(pm.id, pj.value("opacity", 1.0f));
    if (pj.contains("blendMode") && pj["blendMode"].is_string()) {
      const std::string bmStr = pj["blendMode"].get<std::string>();
      if (!bmStr.empty() && bmStr != "auto") {
        if (auto parsedBm = LayerBlendModeFromString(bmStr)) {
          pm.blendMode = *parsedBm;
          pm.blendModeExplicit = true;
        }
      }
    }
    pm.clipBy = pj.value("clipBy", "");
    if (pj.contains("grip") && pj["grip"].is_object()) {
      PartGrip g;
      g.part = pj["grip"].value("part", "");
      if (!g.part.empty() && ReadVec2(pj["grip"], "at", g.atX, g.atY)) {
        pm.grip = g;
      }
    }
    if (pj.contains("angleOpacity") && pj["angleOpacity"].is_object()) {
      PartAngleOpacity ao;
      if (pj["angleOpacity"].contains("x")) ao.x = ParseAxisOpacity(pj["angleOpacity"]["x"]);
      if (pj["angleOpacity"].contains("y")) ao.y = ParseAxisOpacity(pj["angleOpacity"]["y"]);
      if (ao.x.has_value() || ao.y.has_value()) pm.angleOpacity = ao;
    }
    if (pj.contains("zShiftByAngleX") && pj["zShiftByAngleX"].is_object()) {
      const auto& zs = pj["zShiftByAngleX"];
      pm.zShiftByAngleX = PartZShiftByAngleX{
          zs.value("neg", 0.0f), zs.value("pos", 0.0f), zs.value("threshold", 12.0f)};
    }
    pm.physicsScale = ClampF(pj.value("physicsScale", 1.0f), 0.0f, 2.0f);
    pm.overBangs = pj.value("overBangs", true);
    pm.glowOverlay = pj.value("glowOverlay", false);
    pm.glowPhase = pj.value("glowPhase", 0.0f);
    out.parts.push_back(std::move(pm));
  }

  return !out.parts.empty();
}

bool LangRigEngine::AutoDiscoverAndLoadModel(const std::filesystem::path& explicitPath) {
  std::error_code ec;
  if (!explicitPath.empty() && std::filesystem::is_regular_file(explicitPath, ec)) {
    return LoadModelFromFile(explicitPath);
  }
  std::filesystem::path cur = exeDir_;
  for (int depth = 0; depth < 8 && !cur.empty(); ++depth) {
    const auto cand = cur / L"models" / L"qitide" / L"qitide.l2rig.json";
    if (std::filesystem::is_regular_file(cand, ec)) {
      return LoadModelFromFile(std::filesystem::weakly_canonical(cand, ec));
    }
    const auto parent = cur.parent_path();
    if (parent == cur) break;
    cur = parent;
  }
  // Scan models/ for any *.l2rig.json across nearby ancestor directories
  cur = exeDir_;
  for (int depth = 0; depth < 8 && !cur.empty(); ++depth) {
    const auto d = cur / L"models";
    if (std::filesystem::is_directory(d, ec)) {
      for (const auto& entry : std::filesystem::recursive_directory_iterator(d, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const auto fname = entry.path().filename().u8string();
        const std::string s(fname.begin(), fname.end());
        if (s.size() > 11 && s.substr(s.size() - 11) == ".l2rig.json") {
          return LoadModelFromFile(entry.path());
        }
      }
    }
    const auto parent = cur.parent_path();
    if (parent == cur) break;
    cur = parent;
  }
  return false;
}

void LangRigEngine::ApplyHotReloadableFields(const RigManifest& next) {
  manifest_.modelName = next.modelName;
  manifest_.rigVersion = next.rigVersion;
  manifest_.headPivotX = next.headPivotX;
  manifest_.headPivotY = next.headPivotY;
  manifest_.neckPivotX = next.neckPivotX;
  manifest_.neckPivotY = next.neckPivotY;
  manifest_.eyeLCenterX = next.eyeLCenterX;
  manifest_.eyeLCenterY = next.eyeLCenterY;
  manifest_.eyeRCenterX = next.eyeRCenterX;
  manifest_.eyeRCenterY = next.eyeRCenterY;
  manifest_.mouthCenterX = next.mouthCenterX;
  manifest_.mouthCenterY = next.mouthCenterY;
  manifest_.bust = next.bust;
  manifest_.faceTurn = next.faceTurn;
  manifest_.expressionAxes = next.expressionAxes;
  manifest_.render = next.render;
  manifest_.kinematics = next.kinematics;
  manifest_.physics = next.physics;
  manifest_.head9Axis = next.head9Axis;
  manifest_.expressions = next.expressions;

  // Update per-part metadata (visibility, opacity, physicsScale, angleOpacity, zShiftByAngleX, overBangs)
  std::unordered_map<std::string, const PartMeta*> byId;
  for (const auto& pm : next.parts) byId[pm.id] = &pm;
  for (auto& lp : parts_) {
    auto it = byId.find(lp.meta.id);
    if (it != byId.end()) {
      const PartMeta& nm = *it->second;
      lp.meta.visible = nm.visible;
      lp.meta.opacity = nm.opacity;
      if (nm.blendModeExplicit) {
        lp.meta.blendMode = nm.blendMode;
        lp.meta.blendModeExplicit = true;
      } else if (lp.meta.blendModeExplicit) {
        lp.meta.blendMode = LayerBlendMode::Normal;
        lp.meta.blendModeExplicit = false;
      }
      lp.meta.physicsScale = nm.physicsScale;
      lp.meta.angleOpacity = nm.angleOpacity;
      lp.meta.zShiftByAngleX = nm.zShiftByAngleX;
      lp.meta.overBangs = nm.overBangs;
      lp.meta.glowOverlay = nm.glowOverlay;
      lp.meta.glowPhase = nm.glowPhase;
      lp.isGlowOverlay = nm.glowOverlay;
      lp.glowPhase = nm.glowPhase;
    }
  }
  sharedVbDirty_ = true;

  physics_.ConfigureFromSpec(manifest_.physics);
  BuildDerivedCaches();
  BuildCoMovingBakedStacks();
  InvalidateAllStaticBands(false);
  forceFullDeform_ = true;
}

bool LangRigEngine::CheckHotReload() {
  if (!modelLoaded_ || currentModelPath_.empty()) return false;
  const auto now = std::chrono::steady_clock::now();
  if (std::chrono::duration<float>(now - lastHotReloadPoll_).count() < 0.25f) return false;
  lastHotReloadPoll_ = now;

  // Live hot-reload for custom .hlsl post-process shaders!
  const bool shaderChanged = postFx_.CheckHotReload();

  std::error_code ec;
  const auto curRigTime = std::filesystem::last_write_time(currentModelPath_, ec);
  bool rigChanged = (!ec && curRigTime != lastRigWriteTime_);
  bool h9Changed = false;
  if (!currentHead9AxisPath_.empty()) {
    const auto curH9Time = std::filesystem::last_write_time(currentHead9AxisPath_, ec);
    if (!ec && curH9Time != lastH9WriteTime_) h9Changed = true;
  }
  bool psdChanged = false;
  if (!currentSourcePsdPath_.empty()) {
    const auto curPsdTime = std::filesystem::last_write_time(currentSourcePsdPath_, ec);
    if (!ec && curPsdTime != lastPsdWriteTime_) psdChanged = true;
  }
  if (!rigChanged && !h9Changed && !psdChanged) return shaderChanged;

  // If the artist saved the source .psd in Photoshop/CSP/Krita, re-extract to app cache & reload textures.
  // If Photoshop is mid-write, LoadModelInternal fails cleanly and we leave lastPsdWriteTime_ unchanged to retry.
  if (psdChanged) {
    if (!LoadModelInternal(currentModelPath_, true, nullptr)) {
      return false;
    }
    hotReloadCount_++;
    return true;
  }

  std::ifstream ifs(currentModelPath_, std::ios::binary);
  if (!ifs) return false;
  json parsed = json::parse(ifs, nullptr, false);
  if (parsed.is_discarded() || !parsed.is_object()) return false;

  RigManifest nextManifest;
  if (!ParseRigJsonIntoManifest(parsed, currentModelPath_.parent_path(), nextManifest, nullptr)) {
    return false;
  }

  lastRigWriteTime_ = std::filesystem::last_write_time(currentModelPath_, ec);
  if (!currentHead9AxisPath_.empty()) {
    lastH9WriteTime_ = std::filesystem::last_write_time(currentHead9AxisPath_, ec);
  }
  rawRigJson_ = std::move(parsed);

  // If part count, sourcePsd, layer, or texture srcs changed, do a clean full reload; otherwise hot-patch in-place (<1ms!)
  bool topologyChanged =
      (nextManifest.parts.size() != parts_.size()) ||
      (nextManifest.sourcePsd != manifest_.sourcePsd);
  if (!topologyChanged) {
    for (const auto& pm : nextManifest.parts) {
      auto it = partIndexById_.find(pm.id);
      if (it == partIndexById_.end() ||
          parts_[it->second].meta.src != pm.src ||
          parts_[it->second].meta.layer != pm.layer) {
        topologyChanged = true;
        break;
      }
    }
  }
  if (topologyChanged) {
    LoadModelInternal(currentModelPath_, false, nullptr);
  } else {
    ApplyHotReloadableFields(nextManifest);
  }
  hotReloadCount_++;
  return true;
}

bool LangRigEngine::ReloadCurrentModel(std::string* outError) {
  if (currentModelPath_.empty()) {
    if (outError) *outError = "NO_MODEL_LOADED";
    return false;
  }
  const bool ok = LoadModelInternal(currentModelPath_, false, outError);
  if (ok) hotReloadCount_++;
  return ok;
}

bool LangRigEngine::RebuildPartsCache(std::string* outError) {
  if (currentModelPath_.empty()) {
    if (outError) *outError = "NO_MODEL_LOADED";
    return false;
  }
  const bool ok = LoadModelInternal(currentModelPath_, true, outError);
  if (ok) hotReloadCount_++;
  return ok;
}

json LangRigEngine::GetRigJson() const {
  json out = rawRigJson_;
  if (out.is_object() && out.contains("parts") && out["parts"].is_array()) {
    for (auto& pj : out["parts"]) {
      if (!pj.is_object()) continue;
      const std::string id = pj.value("id", "");
      auto it = partIndexById_.find(id);
      if (it != partIndexById_.end()) {
        const auto& pm = parts_[it->second].meta;
        pj["visible"] = pm.visible;
        pj["opacity"] = pm.opacity;
        pj["blendMode"] = LayerBlendModeToString(pm.blendMode);
      }
    }
  }
  return out;
}

bool LangRigEngine::PatchRigDotPath(
    const std::string& dotPath,
    const json& value,
    bool saveToDisk,
    std::string* outError) {
  if (!modelLoaded_ || !rawRigJson_.is_object()) {
    if (outError) *outError = "NO_MODEL_LOADED";
    return false;
  }
  json nextJson = rawRigJson_;
  if (!SetJsonDotPath(nextJson, dotPath, value, outError)) {
    return false;
  }
  RigManifest nextManifest;
  if (!ParseRigJsonIntoManifest(nextJson, currentModelPath_.parent_path(), nextManifest, outError)) {
    return false;
  }
  rawRigJson_ = std::move(nextJson);
  ApplyHotReloadableFields(nextManifest);
  hotReloadCount_++;
  if (saveToDisk) {
    return SaveRigToDisk(outError);
  }
  return true;
}

bool LangRigEngine::SaveRigToDisk(std::string* outError) const {
  if (currentModelPath_.empty() || !rawRigJson_.is_object()) {
    if (outError) *outError = "NO_MODEL_PATH";
    return false;
  }
  const std::string dump = rawRigJson_.dump(2) + "\n";
  std::ofstream ofs(currentModelPath_, std::ios::binary | std::ios::trunc);
  if (!ofs) {
    if (outError) *outError = "WRITE_FAILED";
    return false;
  }
  ofs.write(dump.data(), static_cast<std::streamsize>(dump.size()));
  return ofs.good();
}

bool LangRigEngine::RenderPoseToRgba(
    const json& paramsPatchJson,
    uint32_t width,
    uint32_t height,
    std::vector<uint8_t>& outRgba,
    const ViewConfig* viewOverride) {
  if (!device_ || !context_ || !modelLoaded_ || width == 0 || height == 0) return false;

  // Create offscreen RT + CPU staging readback texture
  D3D11_TEXTURE2D_DESC rtDesc = {};
  rtDesc.Width = width;
  rtDesc.Height = height;
  rtDesc.MipLevels = 1;
  rtDesc.ArraySize = 1;
  rtDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  rtDesc.SampleDesc.Count = 1;
  rtDesc.Usage = D3D11_USAGE_DEFAULT;
  rtDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

  Microsoft::WRL::ComPtr<ID3D11Texture2D> rtTex;
  if (FAILED(device_->CreateTexture2D(&rtDesc, nullptr, &rtTex))) return false;

  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
  if (FAILED(device_->CreateRenderTargetView(rtTex.Get(), nullptr, &rtv))) return false;

  D3D11_TEXTURE2D_DESC stDesc = rtDesc;
  stDesc.Usage = D3D11_USAGE_STAGING;
  stDesc.BindFlags = 0;
  stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> stagingTex;
  if (FAILED(device_->CreateTexture2D(&stDesc, nullptr, &stagingTex))) return false;

  ParamValues poseParams;
  if (paramsPatchJson.is_object()) {
    // Allow optional "expression" key inside pose JSON
    if (paramsPatchJson.contains("expression") && paramsPatchJson["expression"].is_string()) {
      const std::string exprId = paramsPatchJson["expression"].get<std::string>();
      for (const auto& ep : manifest_.expressions) {
        if (ep.id == exprId) {
          for (const auto& [pid, val] : ep.params) poseParams[pid] = val;
          break;
        }
      }
    }
    for (auto it = paramsPatchJson.begin(); it != paramsPatchJson.end(); ++it) {
      if (!it.value().is_number()) continue;
      if (auto pid = ParamIdFromName(it.key())) {
        poseParams[*pid] = it.value().get<float>();
      }
    }
  }

  ViewConfig v = viewOverride ? *viewOverride : viewCfg_;
  v.renderPaused = false;
  // Transient offscreen export: do NOT pollute persistent auxTargets_ cache with one-shot 4K targets!
  RenderInternal(poseParams, v, rtv.Get(), width, height, 0.0f, /*cacheAuxTargets=*/false);

  context_->CopyResource(stagingTex.Get(), rtTex.Get());
  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (FAILED(context_->Map(stagingTex.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;

  outRgba.resize(static_cast<size_t>(width) * height * 4);
  const auto* src = static_cast<const uint8_t*>(mapped.pData);
  for (uint32_t y = 0; y < height; ++y) {
    std::memcpy(
        outRgba.data() + static_cast<size_t>(y) * width * 4,
        src + static_cast<size_t>(y) * mapped.RowPitch,
        static_cast<size_t>(width) * 4);
  }
  context_->Unmap(stagingTex.Get(), 0);
  stagingTex.Reset();
  rtv.Reset();
  rtTex.Reset();
  FlushAndSyncGpu(false);
  return true;
}

bool LangRigEngine::CaptureCurrentFramePng(
    const ViewConfig& viewOverride,
    uint32_t width,
    uint32_t height,
    std::vector<uint8_t>& outPng) {
  outPng.clear();
  if (!device_ || !context_ || !modelLoaded_ || width == 0 || height == 0) return false;
  width = std::clamp(width, 64u, 2560u);
  height = std::clamp(height, 64u, 2560u);

  if (obsCapW_ != width || obsCapH_ != height || !obsCapRtTex_ || !obsCapRtv_ || !obsCapStagingTex_) {
    obsCapStagingTex_.Reset();
    obsCapRtv_.Reset();
    obsCapRtTex_.Reset();

    D3D11_TEXTURE2D_DESC rtDesc = {};
    rtDesc.Width = width;
    rtDesc.Height = height;
    rtDesc.MipLevels = 1;
    rtDesc.ArraySize = 1;
    rtDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    rtDesc.SampleDesc.Count = 1;
    rtDesc.Usage = D3D11_USAGE_DEFAULT;
    rtDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(device_->CreateTexture2D(&rtDesc, nullptr, &obsCapRtTex_))) return false;
    if (FAILED(device_->CreateRenderTargetView(obsCapRtTex_.Get(), nullptr, &obsCapRtv_))) return false;

    D3D11_TEXTURE2D_DESC stDesc = rtDesc;
    stDesc.Usage = D3D11_USAGE_STAGING;
    stDesc.BindFlags = 0;
    stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device_->CreateTexture2D(&stDesc, nullptr, &obsCapStagingTex_))) return false;

    obsCapW_ = width;
    obsCapH_ = height;
  }

  RenderCleanFeed(viewOverride, obsCapRtv_.Get(), width, height);
  context_->CopyResource(obsCapStagingTex_.Get(), obsCapRtTex_.Get());

  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (FAILED(context_->Map(obsCapStagingTex_.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;
  const bool ok = qitide::EncodePixelBufferToPngWic(
      static_cast<const uint8_t*>(mapped.pData),
      width,
      height,
      mapped.RowPitch,
      true,
      viewOverride.transparentBg,
      outPng);
  context_->Unmap(obsCapStagingTex_.Get(), 0);
  return ok;
}

bool LangRigEngine::RenderPoseToPng(
    const json& paramsPatchJson,
    uint32_t width,
    uint32_t height,
    const std::filesystem::path& outPngPath,
    const ViewConfig* viewOverride) {
  std::vector<uint8_t> rgba;
  if (!RenderPoseToRgba(paramsPatchJson, width, height, rgba, viewOverride)) return false;
  const bool unpremul = viewOverride ? viewOverride->transparentBg : viewCfg_.transparentBg;
  return qitide::SavePixelBufferToPngWic(rgba.data(), width, height, width * 4, false, unpremul, outPngPath);
}

bool LangRigEngine::RenderSheetToPng(
    const std::filesystem::path& specJsonPath,
    const std::filesystem::path& outPngPath,
    std::string* outError) {
  std::ifstream ifs(specJsonPath, std::ios::binary);
  if (!ifs) {
    if (outError) *outError = "SPEC_OPEN_FAILED";
    return false;
  }
  json spec = json::parse(ifs, nullptr, false);
  if (spec.is_discarded() || !spec.is_object() || !spec.contains("cells") || !spec["cells"].is_array()) {
    if (outError) *outError = "INVALID_SHEET_SPEC";
    return false;
  }

  const auto& cells = spec["cells"];
  if (cells.empty()) {
    if (outError) *outError = "EMPTY_SHEET_CELLS";
    return false;
  }

  const uint32_t cellW = std::max(64u, spec.value("cellWidth", 480u));
  const uint32_t cellH = std::max(64u, spec.value("cellHeight", 640u));
  const uint32_t cols = std::max(1u, std::min<uint32_t>(static_cast<uint32_t>(cells.size()), spec.value("cols", 3u)));
  const uint32_t rows = (static_cast<uint32_t>(cells.size()) + cols - 1) / cols;
  const uint32_t pad = 2;
  const uint32_t sheetW = cols * cellW + (cols + 1) * pad;
  const uint32_t sheetH = rows * cellH + (rows + 1) * pad;

  ViewConfig baseView;
  baseView.zoom = spec.value("zoom", 1.0f);
  baseView.panX = spec.value("panX", 0.0f);
  baseView.panY = spec.value("panY", 0.0f);
  baseView.transparentBg = spec.value("transparent", false);
  if (spec.contains("bgHex") && spec["bgHex"].is_string()) {
    ParseHexRgb(spec["bgHex"].get<std::string>(), baseView.bgR, baseView.bgG, baseView.bgB);
  }

  std::vector<uint8_t> canvas(static_cast<size_t>(sheetW) * sheetH * 4, 220);
  for (size_t i = 3; i < canvas.size(); i += 4) canvas[i] = 255;

  std::vector<uint8_t> cellRgba;
  for (size_t idx = 0; idx < cells.size(); ++idx) {
    const auto& cell = cells[idx];
    ViewConfig cv = baseView;
    if (cell.is_object()) {
      cv.zoom = cell.value("zoom", cv.zoom);
      cv.panX = cell.value("panX", cv.panX);
      cv.panY = cell.value("panY", cv.panY);
      if (cell.contains("bgHex") && cell["bgHex"].is_string()) {
        ParseHexRgb(cell["bgHex"].get<std::string>(), cv.bgR, cv.bgG, cv.bgB);
      }
    }
    const json params = (cell.is_object() && cell.contains("params") && cell["params"].is_object())
                            ? cell["params"]
                            : (cell.is_object() ? cell : json::object());
    if (!RenderPoseToRgba(params, cellW, cellH, cellRgba, &cv)) {
      if (outError) *outError = "CELL_RENDER_FAILED";
      return false;
    }

    const uint32_t gx = static_cast<uint32_t>(idx) % cols;
    const uint32_t gy = static_cast<uint32_t>(idx) / cols;
    const uint32_t ox = pad + gx * (cellW + pad);
    const uint32_t oy = pad + gy * (cellH + pad);
    for (uint32_t y = 0; y < cellH; ++y) {
      std::memcpy(
          canvas.data() + (static_cast<size_t>(oy + y) * sheetW + ox) * 4,
          cellRgba.data() + static_cast<size_t>(y) * cellW * 4,
          static_cast<size_t>(cellW) * 4);
    }
  }

  const bool ok = qitide::SavePixelBufferToPngWic(
      canvas.data(), sheetW, sheetH, sheetW * 4, false, baseView.transparentBg, outPngPath);
  if (!ok && outError) *outError = "PNG_SAVE_FAILED";
  return ok;
}

}  // namespace langrig
