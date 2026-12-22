#include "langrig_graph.hpp"
#include "langrig_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace langrig {

namespace {

using json = nlohmann::json;

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

std::string ReadStr(const json& obj, const char* key, const std::string& fallback = "") {
  if (!obj.is_object()) return fallback;
  auto it = obj.find(key);
  if (it == obj.end() || !it->is_string()) return fallback;
  return it->get<std::string>();
}

bool ReadVec2(const json& obj, const char* key, float& outX, float& outY) {
  if (!obj.is_object() || !obj.contains(key) || !obj[key].is_array() || obj[key].size() < 2) {
    return false;
  }
  if (!obj[key][0].is_number() || !obj[key][1].is_number()) return false;
  outX = obj[key][0].get<float>();
  outY = obj[key][1].get<float>();
  return true;
}

V2NodeType ParseNodeType(const std::string& s) {
  if (s == "mesh_part") return V2NodeType::MeshPart;
  if (s == "warp_deformer") return V2NodeType::WarpDeformer;
  if (s == "bone") return V2NodeType::Bone;
  return V2NodeType::Group;
}

V2BindingProperty ParseBindingProperty(const std::string& s) {
  if (s == "translateY") return V2BindingProperty::TranslateY;
  if (s == "rotation") return V2BindingProperty::Rotation;
  if (s == "scaleX") return V2BindingProperty::ScaleX;
  if (s == "scaleY") return V2BindingProperty::ScaleY;
  if (s == "opacity") return V2BindingProperty::Opacity;
  if (s == "zIndexOffset") return V2BindingProperty::ZIndexOffset;
  if (s == "meshDelta") return V2BindingProperty::MeshDelta;
  if (s == "warpGrid") return V2BindingProperty::WarpGrid;
  if (s == "ikMix") return V2BindingProperty::IkMix;
  if (s == "slotAttachment") return V2BindingProperty::SlotAttachment;
  return V2BindingProperty::TranslateX;
}

V2CombineMode ParseCombineMode(const std::string& s) {
  if (s == "multiply") return V2CombineMode::Multiply;
  if (s == "override") return V2CombineMode::Override;
  return V2CombineMode::Add;
}

float SoftLimitVal(float v, float knee, float limit) {
  const float av = std::fabs(v);
  if (av <= knee || limit <= knee) return v;
  const float span = limit - knee;
  const float excess = av - knee;
  const float soft = knee + span * std::tanh(excess / std::max(1e-4f, span));
  return v >= 0.0f ? soft : -soft;
}

void BilinearSampleWarp(
    int cols,
    int rows,
    const PartRect& bounds,
    const std::vector<float>& gridDeltaXY,
    float px,
    float py,
    float& outDx,
    float& outDy) {
  outDx = 0.0f;
  outDy = 0.0f;
  const int gw = cols + 1;
  const int gh = rows + 1;
  if (cols <= 0 || rows <= 0 || bounds.w <= 1e-4f || bounds.h <= 1e-4f) return;
  if (gridDeltaXY.size() < static_cast<size_t>(gw * gh * 2)) return;

  const float u = std::clamp((px - bounds.x) / bounds.w, 0.0f, 1.0f) * static_cast<float>(cols);
  const float v = std::clamp((py - bounds.y) / bounds.h, 0.0f, 1.0f) * static_cast<float>(rows);
  const int ix0 = std::clamp(static_cast<int>(std::floor(u)), 0, cols - 1);
  const int iy0 = std::clamp(static_cast<int>(std::floor(v)), 0, rows - 1);
  const int ix1 = ix0 + 1;
  const int iy1 = iy0 + 1;
  const float tx = u - static_cast<float>(ix0);
  const float ty = v - static_cast<float>(iy0);

  const auto idx = [&](int gx, int gy) -> size_t {
    return static_cast<size_t>(gy * gw + gx) * 2;
  };
  const size_t i00 = idx(ix0, iy0);
  const size_t i10 = idx(ix1, iy0);
  const size_t i01 = idx(ix0, iy1);
  const size_t i11 = idx(ix1, iy1);

  const float w00 = (1.0f - tx) * (1.0f - ty);
  const float w10 = tx * (1.0f - ty);
  const float w01 = (1.0f - tx) * ty;
  const float w11 = tx * ty;

  outDx = gridDeltaXY[i00] * w00 + gridDeltaXY[i10] * w10 + gridDeltaXY[i01] * w01 + gridDeltaXY[i11] * w11;
  outDy = gridDeltaXY[i00 + 1] * w00 + gridDeltaXY[i10 + 1] * w10 + gridDeltaXY[i01 + 1] * w01 +
          gridDeltaXY[i11 + 1] * w11;
}

bool ParseHead9GridPose(const json& obj, const char* key, Head9AxisGridPose& out) {
  out = {};
  if (!obj.is_object() || !obj.contains(key) || !obj[key].is_object()) return false;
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

Head9AxisGridSet ParseHead9GridSet(const json& j) {
  Head9AxisGridSet gs;
  if (!j.is_object()) return gs;
  ParseHead9GridPose(j, "center", gs.center);
  ParseHead9GridPose(j, "left", gs.left);
  ParseHead9GridPose(j, "right", gs.right);
  ParseHead9GridPose(j, "up", gs.up);
  ParseHead9GridPose(j, "down", gs.down);
  ParseHead9GridPose(j, "upLeft", gs.upLeft);
  ParseHead9GridPose(j, "upRight", gs.upRight);
  ParseHead9GridPose(j, "downLeft", gs.downLeft);
  ParseHead9GridPose(j, "downRight", gs.downRight);
  return gs;
}

}  // namespace

V2Affine2D V2Affine2D::Multiply(const V2Affine2D& l, const V2Affine2D& r) {
  V2Affine2D o;
  o.a = l.a * r.a + l.b * r.c;
  o.b = l.a * r.b + l.b * r.d;
  o.tx = l.a * r.tx + l.b * r.ty + l.tx;
  o.c = l.c * r.a + l.d * r.c;
  o.d = l.c * r.b + l.d * r.d;
  o.ty = l.c * r.tx + l.d * r.ty + l.ty;
  return o;
}

V2Affine2D V2Affine2D::FromTransform(const V2Transform2D& t, float pivotX, float pivotY) {
  const float rad = t.rotation * kDegToRad;
  const float radX = (t.rotation + t.shearX) * kDegToRad;
  const float radY = (t.rotation + 90.0f + t.shearY) * kDegToRad;
  const float a = std::cos(radX) * t.scaleX;
  const float c = std::sin(radX) * t.scaleX;
  const float b = std::cos(radY) * t.scaleY;
  const float d = std::sin(radY) * t.scaleY;
  (void)rad;
  V2Affine2D m;
  m.a = a;
  m.b = b;
  m.c = c;
  m.d = d;
  // Rotate/scale around pivot (pivotX, pivotY), then translate by (t.x, t.y)
  m.tx = t.x + pivotX - (a * pivotX + b * pivotY);
  m.ty = t.y + pivotY - (c * pivotX + d * pivotY);
  return m;
}

void RigGraphRuntime::Clear() {
  loaded_ = false;
  legacyProceduralCompat_ = false;
  nodes_.clear();
  nodeIndexById_.clear();
  topoOrder_.clear();
  params_.clear();
  paramIndexById_.clear();
  bindings_.clear();
  physicsChains_.clear();
  expressions_.clear();
  exprIndexById_.clear();
  trackingMappings_.clear();
  curParams_.clear();
  nodeLocalTransforms_.clear();
  nodeWorldTransforms_.clear();
  nodeWorldOpacity_.clear();
  nodeZOffsets_.clear();
  nodeWorldVisible_.clear();
  warpNodeDeltas_.clear();
  meshNodeDeltas_.clear();
}

bool RigGraphRuntime::LoadFromPackage(
    const PackageFs& pkgFs,
    RigManifest& outManifest,
    json& outRawSummaryJson,
    bool& outUseLegacyProceduralCompat,
    std::string* outError) {
  Clear();
  outManifest = {};
  outUseLegacyProceduralCompat = false;

  json manifestJson;
  if (!pkgFs.ReadJson("manifest.json", manifestJson, outError)) {
    return false;
  }
  if (!manifestJson.is_object() || manifestJson.value("schema", "") != "langrig/2.0") {
    if (outError) *outError = "V2_INVALID_MANIFEST_SCHEMA";
    return false;
  }

  outManifest.format = "langrig/2.0";
  outManifest.version = manifestJson.value("version", "2.0.0");
  outManifest.id = ReadStr(manifestJson, "id", "model");
  outManifest.modelName = ReadStr(manifestJson, "name", outManifest.id);
  outManifest.rigVersion = manifestJson.value("version", "2.0.0");

  if (manifestJson.contains("canvas") && manifestJson["canvas"].is_object()) {
    const auto& cv = manifestJson["canvas"];
    outManifest.canvasWidth = cv.value("width", 996.0f);
    outManifest.canvasHeight = cv.value("height", 1328.0f);
  }

  if (manifestJson.contains("artwork") && manifestJson["artwork"].is_object()) {
    outManifest.sourcePsd = ReadStr(manifestJson["artwork"], "primary", "artwork/main.psd");
  }

  const json& ep = manifestJson.contains("entrypoints") && manifestJson["entrypoints"].is_object()
                       ? manifestJson["entrypoints"]
                       : json::object();
  const std::string graphPath = ReadStr(ep, "graph", "rig/graph.json");
  const std::string paramsPath = ReadStr(ep, "params", "rig/params.json");
  const std::string physicsPath = ReadStr(ep, "physics", "");
  const std::string semanticsPath = ReadStr(ep, "semantics", "");
  const std::string trackingPath = ReadStr(ep, "trackingProfile", "");

  // Optional legacy v1 compatibility metadata (for lossless migrated models like QiTide)
  if (manifestJson.contains("legacyCompat") && manifestJson["legacyCompat"].is_object()) {
    const auto& lc = manifestJson["legacyCompat"];
    if (lc.value("proceduralProfile", "") == "langrig-v1") {
      legacyProceduralCompat_ = true;
      outUseLegacyProceduralCompat = true;
    }
    if (lc.contains("render") && lc["render"].is_object()) {
      const auto& r = lc["render"];
      if (r.contains("bangsShadow") && r["bangsShadow"].is_object()) {
        outManifest.render.bangsShadowAlpha = r["bangsShadow"].value("alpha", 0.16f);
        outManifest.render.bangsShadowOffsetY = r["bangsShadow"].value("offsetY", 7.0f);
      }
      if (r.contains("collarTop") && r["collarTop"].is_number()) {
        outManifest.render.collarTop = r["collarTop"].get<float>();
      }
      outManifest.render.mouthBend = r.value("mouthBend", true);
      outManifest.render.mouthLine = r.value("mouthLine", false);
      outManifest.render.lashBend = r.value("lashBend", true);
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
        outManifest.render.eyeGaze = g;
      }
    }
    if (lc.contains("kinematics") && lc["kinematics"].is_object()) {
      const auto& k = lc["kinematics"];
      if (k.contains("neck") && k["neck"].is_object()) {
        const auto& n = k["neck"];
        outManifest.kinematics.neck.rollFollow = n.value("rollFollow", outManifest.kinematics.neck.rollFollow);
        outManifest.kinematics.neck.overTabRoll = n.value("overTabRoll", outManifest.kinematics.neck.overTabRoll);
        outManifest.kinematics.neck.followX = n.value("followX", outManifest.kinematics.neck.followX);
        outManifest.kinematics.neck.uprightOnBodyRoll =
            n.value("uprightOnBodyRoll", outManifest.kinematics.neck.uprightOnBodyRoll);
        outManifest.kinematics.neck.pitchLengthScale =
            n.value("pitchLengthScale", outManifest.kinematics.neck.pitchLengthScale);
        outManifest.kinematics.neck.collarPinned = n.value("collarPinned", outManifest.kinematics.neck.collarPinned);
      }
      if (k.contains("head") && k["head"].is_object()) {
        const auto& h = k["head"];
        outManifest.kinematics.head.skull3D = h.value("skull3D", outManifest.kinematics.head.skull3D);
        outManifest.kinematics.head.turnRad = h.value("turnRad", outManifest.kinematics.head.turnRad);
        outManifest.kinematics.head.turnSqueeze = h.value("turnSqueeze", outManifest.kinematics.head.turnSqueeze);
        outManifest.kinematics.head.rollScale = h.value("rollScale", outManifest.kinematics.head.rollScale);
        outManifest.kinematics.head.chinLockStrength =
            h.value("chinLockStrength", outManifest.kinematics.head.chinLockStrength);
        outManifest.kinematics.head.chinLockStartV =
            h.value("chinLockStartV", outManifest.kinematics.head.chinLockStartV);
        outManifest.kinematics.head.noseProfileShadow =
            h.value("noseProfileShadow", outManifest.kinematics.head.noseProfileShadow);
        outManifest.kinematics.head.faceTurnPlaneShade =
            h.value("faceTurnPlaneShade", outManifest.kinematics.head.faceTurnPlaneShade);
      }
      if (k.contains("hair") && k["hair"].is_object()) {
        const auto& h = k["hair"];
        outManifest.kinematics.hair.backGravityRelax =
            h.value("backGravityRelax", outManifest.kinematics.hair.backGravityRelax);
        outManifest.kinematics.hair.sideGravityRelax =
            h.value("sideGravityRelax", outManifest.kinematics.hair.sideGravityRelax);
        outManifest.kinematics.hair.chestDarkConstantWidth =
            h.value("chestDarkConstantWidth", outManifest.kinematics.hair.chestDarkConstantWidth);
      }
      if (k.contains("mouth") && k["mouth"].is_object()) {
        const auto& m = k["mouth"];
        outManifest.kinematics.mouth.continuousBend = m.value("mode", "continuous-bend") != "classic";
        outManifest.kinematics.mouth.noTeeth = m.value("noTeeth", outManifest.kinematics.mouth.noTeeth);
        outManifest.kinematics.mouth.tongueOutMinOpen =
            m.value("tongueOutMinOpen", outManifest.kinematics.mouth.tongueOutMinOpen);
      }
      if (k.contains("eyes") && k["eyes"].is_object()) {
        const auto& e = k["eyes"];
        outManifest.kinematics.eyes.lashBend = e.value("lashBend", outManifest.kinematics.eyes.lashBend);
        outManifest.kinematics.eyes.overBangsLashAlpha =
            e.value("overBangsLashAlpha", outManifest.kinematics.eyes.overBangsLashAlpha);
        outManifest.kinematics.eyes.overBangsBrowAlpha =
            e.value("overBangsBrowAlpha", outManifest.kinematics.eyes.overBangsBrowAlpha);
      }
    }
    if (lc.contains("head9AxisRef") && lc["head9AxisRef"].is_string()) {
      json h9Json;
      if (pkgFs.ReadJson(lc["head9AxisRef"].get<std::string>(), h9Json, nullptr) && h9Json.is_object()) {
        outManifest.head9Axis.present = true;
        outManifest.head9Axis.parallaxScale = Clamp01(h9Json.value("parallaxScale", 1.0f));
        if (h9Json.contains("groups") && h9Json["groups"].is_object()) {
          for (auto it = h9Json["groups"].begin(); it != h9Json["groups"].end(); ++it) {
            if (!it.value().is_object()) continue;
            Head9AxisGroupDeform gd;
            gd.group = it.key();
            gd.gridSet = ParseHead9GridSet(it.value());
            if (it.value().contains("bounds") && it.value()["bounds"].is_object()) {
              const auto& b = it.value()["bounds"];
              gd.bounds = {b.value("x", 0.0f), b.value("y", 0.0f), b.value("w", 1.0f), b.value("h", 1.0f)};
            }
            if (it.value().contains("exclude") && it.value()["exclude"].is_array()) {
              for (const auto& ex : it.value()["exclude"]) {
                if (ex.is_string()) gd.exclude.push_back(ex.get<std::string>());
              }
            }
            outManifest.head9Axis.groups.push_back(std::move(gd));
          }
        }
        if (h9Json.contains("parts") && h9Json["parts"].is_object()) {
          for (auto it = h9Json["parts"].begin(); it != h9Json["parts"].end(); ++it) {
            if (it.value().is_object()) {
              outManifest.head9Axis.parts[it.key()] = ParseHead9GridSet(it.value());
            }
          }
        }
      }
    }
  }

  // 1. Optional semantics.json (anchors, agent tags, legacyCompat anchors)
  json semanticsJson;
  std::unordered_map<std::string, json> nodeMetaHints;
  if (!semanticsPath.empty() && pkgFs.Exists(semanticsPath)) {
    if (pkgFs.ReadJson(semanticsPath, semanticsJson, nullptr) && semanticsJson.is_object()) {
      if (semanticsJson.contains("anchors") && semanticsJson["anchors"].is_object()) {
        const auto& a = semanticsJson["anchors"];
        ReadVec2(a, "headPivot", outManifest.headPivotX, outManifest.headPivotY);
        ReadVec2(a, "neckPivot", outManifest.neckPivotX, outManifest.neckPivotY);
        ReadVec2(a, "eyeLCenter", outManifest.eyeLCenterX, outManifest.eyeLCenterY);
        ReadVec2(a, "eyeRCenter", outManifest.eyeRCenterX, outManifest.eyeRCenterY);
        ReadVec2(a, "mouthCenter", outManifest.mouthCenterX, outManifest.mouthCenterY);
      }
      if (semanticsJson.contains("kinematicsHints") && semanticsJson["kinematicsHints"].is_object()) {
        const auto& kh = semanticsJson["kinematicsHints"];
        if (kh.contains("bust") && kh["bust"].is_object()) {
          const auto& b = kh["bust"];
          BustConfig bc;
          if (ReadVec2(b, "left", bc.leftX, bc.leftY) &&
              ReadVec2(b, "right", bc.rightX, bc.rightY) &&
              ReadVec2(b, "radius", bc.radiusX, bc.radiusY)) {
            bc.amount = b.value("amount", 0.0f);
            outManifest.bust = bc;
          }
        }
        if (kh.contains("faceTurn") && kh["faceTurn"].is_object()) {
          const auto& ft = kh["faceTurn"];
          FaceTurnConfig fc;
          fc.chinHeight = ft.value("chinHeight", 1.0f);
          fc.hasNeckJoin = ReadVec2(ft, "neckJoin", fc.neckJoinX, fc.neckJoinY);
          outManifest.faceTurn = fc;
        }
        if (kh.contains("expressionAxes") && kh["expressionAxes"].is_object()) {
          const auto& ea = kh["expressionAxes"];
          ExpressionAxesConfig eac;
          eac.closedMouthDeg = ea.value("closedMouth", 0.0f);
          eac.openMouthDeg = ea.value("openMouth", 0.0f);
          outManifest.expressionAxes = eac;
        }
        if (kh.contains("legacyPartMeta") && kh["legacyPartMeta"].is_object()) {
          for (auto it = kh["legacyPartMeta"].begin(); it != kh["legacyPartMeta"].end(); ++it) {
            if (it.value().is_object()) nodeMetaHints[it.key()] = it.value();
          }
        }
      }
    }
  }

  // 2. rig/graph.json
  json graphJson;
  if (!pkgFs.ReadJson(graphPath, graphJson, outError)) return false;
  if (!graphJson.is_object() || !graphJson.contains("nodes") || !graphJson["nodes"].is_array()) {
    if (outError) *outError = "V2_GRAPH_NODES_MISSING";
    return false;
  }

  const auto& nodesArr = graphJson["nodes"];
  nodes_.reserve(nodesArr.size());
  for (const auto& nj : nodesArr) {
    if (!nj.is_object()) continue;
    V2GraphNode n;
    n.id = ReadStr(nj, "id");
    if (n.id.empty()) continue;
    n.type = ParseNodeType(ReadStr(nj, "type", "group"));
    n.name = ReadStr(nj, "name", n.id);
    n.nameZh = ReadStr(nj, "nameZh", n.name);
    if (nj.contains("parentId") && nj["parentId"].is_string()) {
      n.parentId = nj["parentId"].get<std::string>();
    }
    n.visible = nj.value("visible", true);
    n.opacity = Clamp01(nj.value("opacity", 1.0f));
    n.zIndex = nj.value("zIndex", 0.0f);
    if (nj.contains("blendMode") && nj["blendMode"].is_string()) {
      const std::string bm = nj["blendMode"].get<std::string>();
      if (!bm.empty() && bm != "auto") {
        if (auto parsed = LayerBlendModeFromString(bm)) {
          n.blendMode = *parsed;
          n.blendModeExplicit = true;
        }
      }
    }
    if (nj.contains("transform") && nj["transform"].is_object()) {
      const auto& tj = nj["transform"];
      n.baseTransform.x = tj.value("x", 0.0f);
      n.baseTransform.y = tj.value("y", 0.0f);
      n.baseTransform.rotation = tj.value("rotation", 0.0f);
      n.baseTransform.scaleX = tj.value("scaleX", 1.0f);
      n.baseTransform.scaleY = tj.value("scaleY", 1.0f);
      n.baseTransform.shearX = tj.value("shearX", 0.0f);
      n.baseTransform.shearY = tj.value("shearY", 0.0f);
    }
    ReadVec2(nj, "pivot", n.pivotX, n.pivotY);
    if (nj.contains("bounds") && nj["bounds"].is_object()) {
      const auto& b = nj["bounds"];
      n.bounds = {b.value("x", 0.0f), b.value("y", 0.0f), b.value("w", 1.0f), b.value("h", 1.0f)};
    }
    if (nj.contains("clipBy")) {
      if (nj["clipBy"].is_string() && !nj["clipBy"].get<std::string>().empty()) {
        n.clipBy.push_back(nj["clipBy"].get<std::string>());
      } else if (nj["clipBy"].is_array()) {
        for (const auto& c : nj["clipBy"]) {
          if (c.is_string() && !c.get<std::string>().empty()) n.clipBy.push_back(c.get<std::string>());
        }
      }
    }
    n.clipInverted = nj.value("clipInverted", false);

    if (nj.contains("source") && nj["source"].is_object()) {
      n.psdRelPath = ReadStr(nj["source"], "psd", outManifest.sourcePsd);
      n.layerName = ReadStr(nj["source"], "layerName", n.id);
    }
    if (nj.contains("mesh") && nj["mesh"].is_object()) {
      n.meshCols = std::max(1, nj["mesh"].value("cols", 4));
      n.meshRows = std::max(1, nj["mesh"].value("rows", 4));
    }
    if (nj.contains("warp") && nj["warp"].is_object()) {
      const auto& wj = nj["warp"];
      n.warpCols = std::max(1, wj.value("cols", 2));
      n.warpRows = std::max(1, wj.value("rows", 2));
      if (wj.contains("bounds") && wj["bounds"].is_object()) {
        const auto& wb = wj["bounds"];
        n.warpBounds = {wb.value("x", 0.0f), wb.value("y", 0.0f), wb.value("w", 1.0f), wb.value("h", 1.0f)};
      }
    }
    if (nj.contains("slotId") && nj["slotId"].is_string()) n.slotId = nj["slotId"].get<std::string>();
    if (nj.contains("attachmentId") && nj["attachmentId"].is_string()) {
      n.attachmentId = nj["attachmentId"].get<std::string>();
    }

    // Bridge Bone nodes into SkeletonRuntime
    if (n.type == V2NodeType::Bone) {
      BoneDef bd;
      bd.id = n.id;
      bd.parent = n.parentId;
      bd.x = n.baseTransform.x;
      bd.y = n.baseTransform.y;
      bd.rotation = n.baseTransform.rotation;
      bd.scaleX = n.baseTransform.scaleX;
      bd.scaleY = n.baseTransform.scaleY;
      bd.shearX = n.baseTransform.shearX;
      bd.shearY = n.baseTransform.shearY;
      if (nj.contains("bone") && nj["bone"].is_object()) {
        bd.length = nj["bone"].value("length", 0.0f);
      }
      outManifest.skeleton.bones.push_back(std::move(bd));
    }

    // Bridge MeshPart nodes into RigManifest::parts for unified GPU texture & rendering pipeline
    if (n.type == V2NodeType::MeshPart) {
      PartMeta pm;
      pm.id = n.id;
      pm.name = n.name;
      pm.nameZh = n.nameZh;
      pm.layer = n.layerName.empty() ? n.id : n.layerName;
      pm.zIndex = n.zIndex;
      pm.pivotX = n.pivotX;
      pm.pivotY = n.pivotY;
      pm.bounds = n.bounds;
      pm.meshCols = n.meshCols;
      pm.meshRows = n.meshRows;
      pm.visible = n.visible;
      pm.opacity = n.opacity;
      pm.blendMode = n.blendMode;
      pm.blendModeExplicit = n.blendModeExplicit;
      if (!n.clipBy.empty()) pm.clipBy = n.clipBy.front();
      pm.slot = n.slotId;
      pm.attachment = n.attachmentId;

      // Apply optional semantics/legacy hints for 100% lossless v1 QiTide migration
      auto hintIt = nodeMetaHints.find(pm.id);
      if (hintIt != nodeMetaHints.end()) {
        const auto& h = hintIt->second;
        pm.group = ReadStr(h, "group", "body");
        pm.attach = ReadStr(h, "attach");
        pm.physicsScale = ClampF(h.value("physicsScale", 1.0f), 0.0f, 2.0f);
        pm.overBangs = h.value("overBangs", true);
        pm.glowOverlay = h.value("glowOverlay", false);
        pm.glowPhase = h.value("glowPhase", 0.0f);
        if (h.contains("zShiftByAngleX") && h["zShiftByAngleX"].is_object()) {
          const auto& zs = h["zShiftByAngleX"];
          pm.zShiftByAngleX = PartZShiftByAngleX{
              zs.value("neg", 0.0f), zs.value("pos", 0.0f), zs.value("threshold", 12.0f)};
        }
        if (h.contains("grip") && h["grip"].is_object()) {
          PartGrip g;
          g.part = ReadStr(h["grip"], "part");
          if (!g.part.empty() && ReadVec2(h["grip"], "at", g.atX, g.atY)) pm.grip = g;
        }
      }
      outManifest.parts.push_back(std::move(pm));
    }

    nodeIndexById_[n.id] = static_cast<int>(nodes_.size());
    nodes_.push_back(std::move(n));
  }

  // Resolve parent indices and topological order (parents before children)
  for (auto& n : nodes_) {
    if (!n.parentId.empty()) {
      auto it = nodeIndexById_.find(n.parentId);
      if (it != nodeIndexById_.end()) n.parentIndex = it->second;
    }
  }
  topoOrder_.reserve(nodes_.size());
  std::vector<uint8_t> visited(nodes_.size(), 0);
  auto visitDfs = [&](auto&& self, int idx) -> void {
    if (idx < 0 || idx >= static_cast<int>(nodes_.size()) || visited[idx]) return;
    visited[idx] = 1;
    if (nodes_[idx].parentIndex >= 0) self(self, nodes_[idx].parentIndex);
    topoOrder_.push_back(idx);
  };
  for (int i = 0; i < static_cast<int>(nodes_.size()); ++i) visitDfs(visitDfs, i);

  // Skeleton IK / Transform Constraints / Slots / Skins from rig/graph.json
  if (graphJson.contains("ikConstraints") && graphJson["ikConstraints"].is_array()) {
    for (const auto& ij : graphJson["ikConstraints"]) {
      if (!ij.is_object()) continue;
      IkConstraintDef ik;
      ik.id = ReadStr(ij, "id");
      ik.target = ReadStr(ij, "targetBoneId");
      ik.mix = Clamp01(ij.value("mix", 1.0f));
      ik.bendDirection = ij.value("bendDirection", 1) >= 0 ? 1 : -1;
      ik.compress = ij.value("compress", false);
      ik.stretch = ij.value("stretch", false);
      if (ij.contains("bones") && ij["bones"].is_array()) {
        for (const auto& b : ij["bones"]) {
          if (b.is_string()) ik.bones.push_back(b.get<std::string>());
        }
      }
      if (!ik.id.empty() && !ik.bones.empty() && !ik.target.empty()) {
        outManifest.skeleton.ikConstraints.push_back(std::move(ik));
      }
    }
  }
  if (!outManifest.skeleton.bones.empty()) {
    outManifest.skeleton.present = true;
  }

  // 3. rig/params.json
  json paramsJson;
  if (!pkgFs.ReadJson(paramsPath, paramsJson, outError)) return false;
  if (paramsJson.is_object() && paramsJson.contains("parameters") && paramsJson["parameters"].is_array()) {
    for (const auto& pj : paramsJson["parameters"]) {
      if (!pj.is_object()) continue;
      V2ParamDef pd;
      pd.id = ReadStr(pj, "id");
      if (pd.id.empty()) continue;
      pd.name = ReadStr(pj, "name", pd.id);
      pd.nameZh = ReadStr(pj, "nameZh", pd.name);
      pd.group = ReadStr(pj, "group", "general");
      pd.minVal = pj.value("min", -1.0f);
      pd.defaultVal = pj.value("default", 0.0f);
      pd.maxVal = pj.value("max", 1.0f);
      pd.repeat = pj.value("repeat", false);
      paramIndexById_[pd.id] = static_cast<int>(params_.size());
      params_.push_back(std::move(pd));
    }
  }
  if (paramsJson.is_object() && paramsJson.contains("bindings") && paramsJson["bindings"].is_array()) {
    for (const auto& bj : paramsJson["bindings"]) {
      if (!bj.is_object()) continue;
      V2ParamBinding b;
      b.id = ReadStr(bj, "id");
      b.targetNodeId = ReadStr(bj, "targetNodeId");
      auto nit = nodeIndexById_.find(b.targetNodeId);
      if (nit == nodeIndexById_.end()) continue;
      b.targetNodeIndex = nit->second;
      b.property = ParseBindingProperty(ReadStr(bj, "property", "translateX"));
      b.combine = ParseCombineMode(ReadStr(bj, "combine", "add"));

      if (!bj.contains("inputs") || !bj["inputs"].is_array()) continue;
      for (const auto& inp : bj["inputs"]) {
        if (!inp.is_string()) continue;
        auto pit = paramIndexById_.find(inp.get<std::string>());
        if (pit != paramIndexById_.end()) b.inputParamIndices.push_back(pit->second);
      }
      if (b.inputParamIndices.empty()) continue;

      b.axisValues.resize(b.inputParamIndices.size());
      if (bj.contains("keyforms") && bj["keyforms"].is_array()) {
        for (const auto& kj : bj["keyforms"]) {
          if (!kj.is_object() || !kj.contains("coords") || !kj["coords"].is_array()) continue;
          V2Keyform kf;
          for (const auto& c : kj["coords"]) {
            if (c.is_number()) kf.coords.push_back(c.get<float>());
          }
          if (kf.coords.size() != b.inputParamIndices.size()) continue;
          for (size_t d = 0; d < kf.coords.size(); ++d) {
            b.axisValues[d].push_back(kf.coords[d]);
          }
          if (kj.contains("value")) {
            const auto& v = kj["value"];
            if (v.is_number()) {
              kf.scalarValue = v.get<float>();
            } else if (v.is_string()) {
              kf.stringValue = v.get<std::string>();
            } else if (v.is_array()) {
              kf.vectorValue.reserve(v.size());
              for (const auto& fv : v) {
                kf.vectorValue.push_back(fv.is_number() ? fv.get<float>() : 0.0f);
              }
            }
          } else if (kj.contains("valueRef") && kj["valueRef"].is_string()) {
            json extVal;
            if (pkgFs.ReadJson(kj["valueRef"].get<std::string>(), extVal, nullptr) && extVal.is_array()) {
              kf.vectorValue.reserve(extVal.size());
              for (const auto& fv : extVal) {
                kf.vectorValue.push_back(fv.is_number() ? fv.get<float>() : 0.0f);
              }
            }
          }
          b.keyforms.push_back(std::move(kf));
        }
      }
      for (auto& ax : b.axisValues) {
        std::sort(ax.begin(), ax.end());
        ax.erase(std::unique(ax.begin(), ax.end(), [](float a, float c) { return std::fabs(a - c) < 1e-4f; }),
                 ax.end());
      }
      if (!b.keyforms.empty()) {
        bindings_.push_back(std::move(b));
      }
    }
  }

  // 4. Optional rig/physics.json
  if (!physicsPath.empty() && pkgFs.Exists(physicsPath)) {
    json physJson;
    if (pkgFs.ReadJson(physicsPath, physJson, nullptr) && physJson.is_object()) {
      physicsSubstepHz_ = std::clamp(physJson.value("substepHz", 480), 60, 960);
      if (physJson.contains("softLimits") && physJson["softLimits"].is_object()) {
        const auto& sl = physJson["softLimits"];
        softOutKnee_ = sl.value("outKnee", 0.70f);
        softOutLimit_ = sl.value("outLimit", 1.25f);
        outManifest.physics.softLimits.outKnee = softOutKnee_;
        outManifest.physics.softLimits.outLimit = softOutLimit_;
        outManifest.physics.softLimits.brakeStart = sl.value("brakeStart", outManifest.physics.softLimits.brakeStart);
        outManifest.physics.softLimits.brakeEnd = sl.value("brakeEnd", outManifest.physics.softLimits.brakeEnd);
        outManifest.physics.softLimits.springKnee = sl.value("springKnee", outManifest.physics.softLimits.springKnee);
      }
      if (physJson.contains("chains") && physJson["chains"].is_array()) {
        for (const auto& cj : physJson["chains"]) {
          if (!cj.is_object()) continue;
          V2PhysicsChain ch;
          ch.id = ReadStr(cj, "id");
          ch.name = ReadStr(cj, "name", ch.id);
          ch.enabled = cj.value("enabled", true);
          if (cj.contains("inputs") && cj["inputs"].is_array()) {
            for (const auto& ij : cj["inputs"]) {
              if (!ij.is_object()) continue;
              auto pit = paramIndexById_.find(ReadStr(ij, "paramId"));
              if (pit == paramIndexById_.end()) continue;
              V2PhysicsInput pi;
              pi.paramIndex = pit->second;
              pi.weight = ij.value("weight", 1.0f);
              const std::string ax = ReadStr(ij, "axis", "x");
              pi.axis = (ax == "y") ? 1 : (ax == "angle" ? 2 : 0);
              ch.inputs.push_back(pi);
            }
          }
          if (cj.contains("pendulums") && cj["pendulums"].is_array()) {
            for (const auto& pj : cj["pendulums"]) {
              if (!pj.is_object()) continue;
              V2PhysicsPendulum p;
              p.length = std::max(0.05f, pj.value("length", 1.0f));
              p.reaction = pj.value("reaction", 1.0f);
              p.damping = std::max(0.0f, pj.value("damping", 5.0f));
              p.stiffness = std::max(0.0f, pj.value("stiffness", 40.0f));
              p.scale = pj.value("scale", 1.0f);
              ch.pendulums.push_back(p);
            }
          }
          if (cj.contains("outputs") && cj["outputs"].is_array()) {
            for (const auto& oj : cj["outputs"]) {
              if (!oj.is_object()) continue;
              V2PhysicsOutput po;
              const std::string tt = ReadStr(oj, "targetType", "param");
              po.targetType = (tt == "node") ? 1 : (tt == "bone" ? 2 : 0);
              po.targetId = ReadStr(oj, "targetId");
              po.property = ParseBindingProperty(ReadStr(oj, "property", "rotation"));
              po.scale = oj.value("scale", 1.0f);
              if (po.targetType == 0) {
                auto pit = paramIndexById_.find(po.targetId);
                if (pit != paramIndexById_.end()) po.targetIndex = pit->second;
              } else {
                auto nit = nodeIndexById_.find(po.targetId);
                if (nit != nodeIndexById_.end()) po.targetIndex = nit->second;
              }
              ch.outputs.push_back(std::move(po));
            }
          }
          if (!ch.pendulums.empty()) {
            physicsChains_.push_back(std::move(ch));
          }
        }
      }
      // Restore legacy v1 chain defaults if stored in legacyCompat
      if (manifestJson.contains("legacyCompat") && manifestJson["legacyCompat"].is_object() &&
          manifestJson["legacyCompat"].contains("physicsDefaults") &&
          manifestJson["legacyCompat"]["physicsDefaults"].is_object()) {
        const auto& d = manifestJson["legacyCompat"]["physicsDefaults"];
        outManifest.physics.defaults.enabled = d.value("enabled", true);
        outManifest.physics.defaults.hairStiffness = d.value("hairStiffness", 1.0f);
        outManifest.physics.defaults.hairDamping = d.value("hairDamping", 0.72f);
        outManifest.physics.defaults.eyeJellyIntensity = d.value("eyeJellyIntensity", 1.0f);
        outManifest.physics.defaults.clothIntensity = d.value("clothIntensity", 1.15f);
        outManifest.physics.defaults.earBounce = d.value("earBounce", 1.1f);
        outManifest.physics.defaults.bustIntensity = d.value("bustIntensity", 1.0f);
        outManifest.physics.defaults.bustSoftness = d.value("bustSoftness", 1.0f);
        outManifest.physics.defaults.breathEnabled = d.value("breathEnabled", true);
        outManifest.physics.defaults.breathSpeed = d.value("breathSpeed", 1.0f);
        outManifest.physics.defaults.breathAmp = d.value("breathAmp", 1.0f);
        outManifest.physics.defaults.autoBlink = d.value("autoBlink", true);
        outManifest.physics.defaults.blinkInterval = d.value("blinkInterval", 3.4f);
        outManifest.physics.defaults.ledPulse = d.value("ledPulse", true);
      }
    }
  }

  // 5. Expressions from entrypoints.expressions[]
  if (ep.contains("expressions") && ep["expressions"].is_array()) {
    for (const auto& expPathJson : ep["expressions"]) {
      if (!expPathJson.is_string()) continue;
      json ej;
      if (!pkgFs.ReadJson(expPathJson.get<std::string>(), ej, nullptr) || !ej.is_object()) continue;
      V2ExpressionDef ed;
      ed.id = ReadStr(ej, "id");
      if (ed.id.empty()) continue;
      ed.name = ReadStr(ej, "name", ed.id);
      ed.nameZh = ReadStr(ej, "nameZh", ed.name);
      ed.fadeInSec = ej.value("fadeInSec", 0.25f);
      ed.fadeOutSec = ej.value("fadeOutSec", 0.25f);
      if (ej.contains("exclusiveGroup") && ej["exclusiveGroup"].is_string()) {
        ed.exclusiveGroup = ej["exclusiveGroup"].get<std::string>();
      }

      ExpressionPreset legacyPreset;
      legacyPreset.id = ed.id;
      legacyPreset.name = ed.name;
      legacyPreset.nameZh = ed.nameZh;

      if (ej.contains("params") && ej["params"].is_array()) {
        for (const auto& pj : ej["params"]) {
          if (!pj.is_object()) continue;
          V2ExpressionParamOp op;
          op.paramId = ReadStr(pj, "id");
          op.value = pj.value("value", 0.0f);
          op.blend = ParseCombineMode(ReadStr(pj, "blend", "override"));
          auto pit = paramIndexById_.find(op.paramId);
          if (pit != paramIndexById_.end()) op.paramIndex = pit->second;
          if (auto legacyPid = ParamIdFromName(op.paramId)) {
            legacyPreset.params[*legacyPid] = op.value;
          }
          ExpressionParamOp rawOp;
          rawOp.value = op.value;
          rawOp.blend = (op.blend == V2CombineMode::Add)
                            ? ExpressionBlendMode::Add
                            : (op.blend == V2CombineMode::Multiply ? ExpressionBlendMode::Multiply
                                                                   : ExpressionBlendMode::Overwrite);
          legacyPreset.rawParams[op.paramId] = rawOp;
          ed.params.push_back(std::move(op));
        }
      }
      if (ej.contains("nodeVisibility") && ej["nodeVisibility"].is_array()) {
        for (const auto& vj : ej["nodeVisibility"]) {
          if (!vj.is_object()) continue;
          V2ExpressionVisOp vo;
          vo.nodeId = ReadStr(vj, "nodeId");
          vo.visible = vj.value("visible", true);
          if (vj.contains("opacity") && vj["opacity"].is_number()) {
            vo.hasOpacity = true;
            vo.opacity = Clamp01(vj["opacity"].get<float>());
          }
          auto nit = nodeIndexById_.find(vo.nodeId);
          if (nit != nodeIndexById_.end()) vo.nodeIndex = nit->second;
          ed.nodeVisibility.push_back(std::move(vo));
        }
      }
      exprIndexById_[ed.id] = static_cast<int>(expressions_.size());
      expressions_.push_back(std::move(ed));
      outManifest.expressions.push_back(std::move(legacyPreset));
    }
  }

  // 6. Optional tracking profile
  if (!trackingPath.empty() && pkgFs.Exists(trackingPath)) {
    json tj;
    if (pkgFs.ReadJson(trackingPath, tj, nullptr) && tj.is_object() && tj.contains("mappings") &&
        tj["mappings"].is_array()) {
      for (const auto& mj : tj["mappings"]) {
        if (!mj.is_object()) continue;
        auto pit = paramIndexById_.find(ReadStr(mj, "targetParamId"));
        if (pit == paramIndexById_.end()) continue;
        V2TrackingMapping tm;
        tm.source = ReadStr(mj, "source");
        tm.targetParamIndex = pit->second;
        tm.inMin = mj.value("inMin", 0.0f);
        tm.inMax = mj.value("inMax", 1.0f);
        tm.outMin = mj.value("outMin", 0.0f);
        tm.outMax = mj.value("outMax", 1.0f);
        tm.smoothing = Clamp01(mj.value("smoothing", 0.15f));
        tm.deadzone = std::max(0.0f, mj.value("deadzone", 0.0f));
        tm.invert = mj.value("invert", false);
        trackingMappings_.push_back(std::move(tm));
      }
    }
  }

  if (outManifest.parts.empty()) {
    if (outError) *outError = "V2_NO_MESH_PARTS";
    return false;
  }

  // Build compact JSON summary for Studio /api/rig inspection (preserving v1 UI expectations)
  json partsSummary = json::array();
  for (const auto& pm : outManifest.parts) {
    partsSummary.push_back({
        {"id", pm.id},
        {"name", pm.name},
        {"nameZh", pm.nameZh},
        {"group", pm.group},
        {"layer", pm.layer},
        {"zIndex", pm.zIndex},
        {"visible", pm.visible},
        {"opacity", pm.opacity},
        {"blendMode", pm.blendModeExplicit ? LayerBlendModeToString(pm.blendMode) : "auto"},
        {"clipBy", pm.clipBy.empty() ? json(nullptr) : json(pm.clipBy)},
    });
  }
  json exprSummary = json::array();
  for (const auto& epItem : outManifest.expressions) {
    exprSummary.push_back({{"id", epItem.id}, {"name", epItem.name}, {"nameZh", epItem.nameZh}});
  }
  outRawSummaryJson = {
      {"format", "langrig/2.0"},
      {"schema", "langrig/2.0"},
      {"version", outManifest.version},
      {"meta", {{"id", outManifest.id}, {"name", outManifest.modelName}, {"rigVersion", outManifest.rigVersion}}},
      {"canvas", {{"width", outManifest.canvasWidth}, {"height", outManifest.canvasHeight}}},
      {"sourcePsd", outManifest.sourcePsd},
      {"packageMode", pkgFs.IsArchive() ? "zip" : "directory"},
      {"pureDataDriven", !legacyProceduralCompat_},
      {"manifest", manifestJson},
      {"parts", partsSummary},
      {"expressions", exprSummary},
  };

  curParams_.assign(params_.size(), 0.0f);
  nodeLocalTransforms_.resize(nodes_.size());
  nodeWorldTransforms_.resize(nodes_.size());
  nodeWorldOpacity_.assign(nodes_.size(), 1.0f);
  nodeZOffsets_.assign(nodes_.size(), 0.0f);
  nodeWorldVisible_.assign(nodes_.size(), 1);
  warpNodeDeltas_.resize(nodes_.size());
  meshNodeDeltas_.resize(nodes_.size());

  loaded_ = true;
  return true;
}

void RigGraphRuntime::BindEnginePartIndices(const std::unordered_map<std::string, size_t>& partIndexById) {
  for (auto& n : nodes_) {
    n.enginePartIndex = -1;
    if (n.type == V2NodeType::MeshPart) {
      auto it = partIndexById.find(n.id);
      if (it != partIndexById.end()) {
        n.enginePartIndex = static_cast<int>(it->second);
      }
    }
  }
}

void RigGraphRuntime::ResetPhysics() {
  for (auto& ch : physicsChains_) {
    ch.prevInput = 0.0f;
    ch.hasPrevInput = false;
    for (auto& p : ch.pendulums) {
      p.angle = 0.0f;
      p.velocity = 0.0f;
    }
  }
}

float RigGraphRuntime::EvaluateScalarBinding(
    const V2ParamBinding& b,
    const std::vector<float>& paramVals) const {
  if (b.keyforms.empty() || b.inputParamIndices.empty()) return 0.0f;
  const size_t dims = b.inputParamIndices.size();

  if (dims == 1) {
    const float x = paramVals[static_cast<size_t>(b.inputParamIndices[0])];
    const V2Keyform* lo = nullptr;
    const V2Keyform* hi = nullptr;
    for (const auto& kf : b.keyforms) {
      const float kx = kf.coords[0];
      if (kx <= x && (!lo || kx > lo->coords[0])) lo = &kf;
      if (kx >= x && (!hi || kx < hi->coords[0])) hi = &kf;
    }
    if (!lo && !hi) return 0.0f;
    if (!lo) return hi->scalarValue;
    if (!hi || std::fabs(hi->coords[0] - lo->coords[0]) < 1e-5f) return lo->scalarValue;
    const float t = (x - lo->coords[0]) / (hi->coords[0] - lo->coords[0]);
    return lo->scalarValue + (hi->scalarValue - lo->scalarValue) * t;
  }

  // Inverse-distance / multilinear grid interpolation for 2D & 3D bindings
  // First try exact axis-aligned multilinear lookup for 2D grids (e.g., 3x3 Head 9-Axis)
  if (dims == 2 && b.axisValues[0].size() >= 2 && b.axisValues[1].size() >= 2) {
    const float x = paramVals[static_cast<size_t>(b.inputParamIndices[0])];
    const float y = paramVals[static_cast<size_t>(b.inputParamIndices[1])];
    auto findSpan = [](const std::vector<float>& ax, float v, float& a0, float& a1, float& t) {
      if (v <= ax.front()) { a0 = a1 = ax.front(); t = 0.0f; return; }
      if (v >= ax.back()) { a0 = a1 = ax.back(); t = 0.0f; return; }
      for (size_t i = 0; i + 1 < ax.size(); ++i) {
        if (v >= ax[i] && v <= ax[i + 1]) {
          a0 = ax[i]; a1 = ax[i + 1];
          t = (a1 - a0) > 1e-5f ? (v - a0) / (a1 - a0) : 0.0f;
          return;
        }
      }
      a0 = a1 = ax.back(); t = 0.0f;
    };
    float x0 = 0, x1 = 0, tx = 0, y0 = 0, y1 = 0, ty = 0;
    findSpan(b.axisValues[0], x, x0, x1, tx);
    findSpan(b.axisValues[1], y, y0, y1, ty);
    auto findKf = [&](float cx, float cy) -> const V2Keyform* {
      for (const auto& kf : b.keyforms) {
        if (std::fabs(kf.coords[0] - cx) < 1e-3f && std::fabs(kf.coords[1] - cy) < 1e-3f) return &kf;
      }
      return nullptr;
    };
    const V2Keyform* k00 = findKf(x0, y0);
    const V2Keyform* k10 = findKf(x1, y0);
    const V2Keyform* k01 = findKf(x0, y1);
    const V2Keyform* k11 = findKf(x1, y1);
    if (k00 && k10 && k01 && k11) {
      const float v0 = k00->scalarValue + (k10->scalarValue - k00->scalarValue) * tx;
      const float v1 = k01->scalarValue + (k11->scalarValue - k01->scalarValue) * tx;
      return v0 + (v1 - v0) * ty;
    }
  }

  // Fallback smooth IDW interpolation for arbitrary scattered 2D/3D keyforms
  double sumW = 0.0;
  double sumV = 0.0;
  for (const auto& kf : b.keyforms) {
    double dist2 = 0.0;
    for (size_t d = 0; d < dims; ++d) {
      const double diff = static_cast<double>(paramVals[static_cast<size_t>(b.inputParamIndices[d])]) - kf.coords[d];
      dist2 += diff * diff;
    }
    if (dist2 < 1e-8) return kf.scalarValue;
    const double w = 1.0 / dist2;
    sumW += w;
    sumV += w * kf.scalarValue;
  }
  return sumW > 0.0 ? static_cast<float>(sumV / sumW) : 0.0f;
}

void RigGraphRuntime::EvaluateVectorBinding(
    const V2ParamBinding& b,
    const std::vector<float>& paramVals,
    std::vector<float>& outVec) const {
  outVec.clear();
  if (b.keyforms.empty() || b.inputParamIndices.empty()) return;
  const size_t vecLen = b.keyforms.front().vectorValue.size();
  if (vecLen == 0) return;
  outVec.assign(vecLen, 0.0f);

  const size_t dims = b.inputParamIndices.size();
  if (dims == 1) {
    const float x = paramVals[static_cast<size_t>(b.inputParamIndices[0])];
    const V2Keyform* lo = nullptr;
    const V2Keyform* hi = nullptr;
    for (const auto& kf : b.keyforms) {
      if (kf.vectorValue.size() != vecLen) continue;
      const float kx = kf.coords[0];
      if (kx <= x && (!lo || kx > lo->coords[0])) lo = &kf;
      if (kx >= x && (!hi || kx < hi->coords[0])) hi = &kf;
    }
    if (!lo && !hi) return;
    if (!lo) { outVec = hi->vectorValue; return; }
    if (!hi || std::fabs(hi->coords[0] - lo->coords[0]) < 1e-5f) { outVec = lo->vectorValue; return; }
    const float t = (x - lo->coords[0]) / (hi->coords[0] - lo->coords[0]);
    for (size_t i = 0; i < vecLen; ++i) {
      outVec[i] = lo->vectorValue[i] + (hi->vectorValue[i] - lo->vectorValue[i]) * t;
    }
    return;
  }

  if (dims == 2 && b.axisValues[0].size() >= 2 && b.axisValues[1].size() >= 2) {
    const float x = paramVals[static_cast<size_t>(b.inputParamIndices[0])];
    const float y = paramVals[static_cast<size_t>(b.inputParamIndices[1])];
    auto findSpan = [](const std::vector<float>& ax, float v, float& a0, float& a1, float& t) {
      if (v <= ax.front()) { a0 = a1 = ax.front(); t = 0.0f; return; }
      if (v >= ax.back()) { a0 = a1 = ax.back(); t = 0.0f; return; }
      for (size_t i = 0; i + 1 < ax.size(); ++i) {
        if (v >= ax[i] && v <= ax[i + 1]) {
          a0 = ax[i]; a1 = ax[i + 1];
          t = (a1 - a0) > 1e-5f ? (v - a0) / (a1 - a0) : 0.0f;
          return;
        }
      }
      a0 = a1 = ax.back(); t = 0.0f;
    };
    float x0 = 0, x1 = 0, tx = 0, y0 = 0, y1 = 0, ty = 0;
    findSpan(b.axisValues[0], x, x0, x1, tx);
    findSpan(b.axisValues[1], y, y0, y1, ty);
    auto findKf = [&](float cx, float cy) -> const V2Keyform* {
      for (const auto& kf : b.keyforms) {
        if (kf.vectorValue.size() == vecLen &&
            std::fabs(kf.coords[0] - cx) < 1e-3f && std::fabs(kf.coords[1] - cy) < 1e-3f) {
          return &kf;
        }
      }
      return nullptr;
    };
    const V2Keyform* k00 = findKf(x0, y0);
    const V2Keyform* k10 = findKf(x1, y0);
    const V2Keyform* k01 = findKf(x0, y1);
    const V2Keyform* k11 = findKf(x1, y1);
    if (k00 && k10 && k01 && k11) {
      const float w00 = (1.0f - tx) * (1.0f - ty);
      const float w10 = tx * (1.0f - ty);
      const float w01 = (1.0f - tx) * ty;
      const float w11 = tx * ty;
      for (size_t i = 0; i < vecLen; ++i) {
        outVec[i] = k00->vectorValue[i] * w00 + k10->vectorValue[i] * w10 +
                    k01->vectorValue[i] * w01 + k11->vectorValue[i] * w11;
      }
      return;
    }
  }
}

void RigGraphRuntime::EvaluateFrame(
    float dt,
    const ParamValues& baseParams,
    const std::unordered_map<std::string, float>& extraParams,
    const std::vector<std::string>& activeExpressionIds,
    bool physicsEnabled,
    std::vector<V2EvaluatedPartState>& outPartStates,
    size_t enginePartCount) {
  outPartStates.resize(enginePartCount);
  if (!loaded_) return;

  // Stage 1: Reset parameters to defaults, then overlay Live2D standard + custom parameters
  for (size_t i = 0; i < params_.size(); ++i) {
    curParams_[i] = params_[i].defaultVal;
    if (auto pid = ParamIdFromName(params_[i].id)) {
      curParams_[i] = baseParams[*pid];
    }
    auto exIt = extraParams.find(params_[i].id);
    if (exIt != extraParams.end() && std::isfinite(exIt->second)) {
      curParams_[i] = exIt->second;
    }
  }

  // Stage 4: Explicit Expression Mixing Stack (override -> add -> multiply) + node visibility
  std::vector<uint8_t> exprNodeVisOverride(nodes_.size(), 0);
  std::vector<uint8_t> exprNodeVisVal(nodes_.size(), 1);
  std::vector<uint8_t> exprNodeOpOverride(nodes_.size(), 0);
  std::vector<float> exprNodeOpVal(nodes_.size(), 1.0f);

  for (const auto& eid : activeExpressionIds) {
    auto it = exprIndexById_.find(eid);
    if (it == exprIndexById_.end()) continue;
    const auto& ed = expressions_[static_cast<size_t>(it->second)];
    for (const auto& op : ed.params) {
      if (op.paramIndex < 0 || op.paramIndex >= static_cast<int>(curParams_.size())) continue;
      float& dst = curParams_[static_cast<size_t>(op.paramIndex)];
      if (op.blend == V2CombineMode::Override) dst = op.value;
      else if (op.blend == V2CombineMode::Add) dst += op.value;
      else if (op.blend == V2CombineMode::Multiply) dst *= op.value;
    }
    for (const auto& vo : ed.nodeVisibility) {
      if (vo.nodeIndex < 0 || vo.nodeIndex >= static_cast<int>(nodes_.size())) continue;
      exprNodeVisOverride[static_cast<size_t>(vo.nodeIndex)] = 1;
      exprNodeVisVal[static_cast<size_t>(vo.nodeIndex)] = vo.visible ? 1 : 0;
      if (vo.hasOpacity) {
        exprNodeOpOverride[static_cast<size_t>(vo.nodeIndex)] = 1;
        exprNodeOpVal[static_cast<size_t>(vo.nodeIndex)] = vo.opacity;
      }
    }
  }

  // Stage 7: Generic 480Hz Secondary Physics Chains
  const float safeDt = ClampF(dt, 0.0f, 0.05f);
  const int substeps = (physicsEnabled && safeDt > 0.0f)
                           ? std::max(1, static_cast<int>(std::ceil(safeDt * static_cast<float>(physicsSubstepHz_))))
                           : 0;
  const float subDt = substeps > 0 ? (safeDt / static_cast<float>(substeps)) : 0.0f;

  // Reset per-node local state before applying bindings & physics outputs
  for (size_t i = 0; i < nodes_.size(); ++i) {
    nodeLocalTransforms_[i] = nodes_[i].baseTransform;
    nodeWorldOpacity_[i] = exprNodeOpOverride[i] ? exprNodeOpVal[i] : nodes_[i].opacity;
    nodeZOffsets_[i] = 0.0f;
    nodeWorldVisible_[i] = exprNodeVisOverride[i] ? exprNodeVisVal[i] : (nodes_[i].visible ? 1 : 0);
    warpNodeDeltas_[i].clear();
    meshNodeDeltas_[i].clear();
  }

  if (physicsEnabled && substeps > 0) {
    for (auto& ch : physicsChains_) {
      if (!ch.enabled || ch.pendulums.empty()) continue;
      float driver = 0.0f;
      for (const auto& inp : ch.inputs) {
        if (inp.paramIndex >= 0 && inp.paramIndex < static_cast<int>(curParams_.size())) {
          driver += curParams_[static_cast<size_t>(inp.paramIndex)] * inp.weight;
        }
      }
      const float velIn = ch.hasPrevInput ? ((driver - ch.prevInput) / std::max(1e-4f, safeDt)) : 0.0f;
      ch.prevInput = driver;
      ch.hasPrevInput = true;

      for (int step = 0; step < substeps; ++step) {
        float parentAngle = 0.0f;
        for (size_t pIdx = 0; pIdx < ch.pendulums.size(); ++pIdx) {
          auto& p = ch.pendulums[pIdx];
          const float target = (pIdx == 0) ? (-velIn * 0.015f * p.reaction) : (parentAngle * p.reaction);
          const float acc = (target - p.angle) * (p.stiffness / std::max(0.1f, p.length)) - p.damping * p.velocity;
          p.velocity += acc * subDt;
          p.angle = SoftLimitVal(p.angle + p.velocity * subDt, softOutKnee_, softOutLimit_);
          parentAngle = p.angle;
        }
      }

      const float outVal = ch.pendulums.back().angle * ch.pendulums.back().scale;
      for (const auto& out : ch.outputs) {
        if (out.targetType == 0 && out.targetIndex >= 0 &&
            out.targetIndex < static_cast<int>(curParams_.size())) {
          curParams_[static_cast<size_t>(out.targetIndex)] += outVal * out.scale;
        } else if (out.targetType == 1 && out.targetIndex >= 0 &&
                   out.targetIndex < static_cast<int>(nodes_.size())) {
          auto& tr = nodeLocalTransforms_[static_cast<size_t>(out.targetIndex)];
          if (out.property == V2BindingProperty::TranslateX) tr.x += outVal * out.scale;
          else if (out.property == V2BindingProperty::TranslateY) tr.y += outVal * out.scale;
          else tr.rotation += outVal * out.scale;
        }
      }
    }
  }

  // Stage 8: Clamp all parameters to [min, max]
  for (size_t i = 0; i < params_.size(); ++i) {
    const auto& pd = params_[i];
    if (pd.repeat && (pd.maxVal - pd.minVal) > 1e-4f) {
      const float span = pd.maxVal - pd.minVal;
      float v = std::fmod(curParams_[i] - pd.minVal, span);
      if (v < 0.0f) v += span;
      curParams_[i] = pd.minVal + v;
    } else {
      curParams_[i] = ClampF(curParams_[i], pd.minVal, pd.maxVal);
    }
  }

  // Stage 9A: Evaluate all explicit parameter bindings
  std::vector<float> tmpVec;
  for (const auto& b : bindings_) {
    if (b.targetNodeIndex < 0 || b.targetNodeIndex >= static_cast<int>(nodes_.size())) continue;
    const size_t ni = static_cast<size_t>(b.targetNodeIndex);
    if (b.property == V2BindingProperty::MeshDelta || b.property == V2BindingProperty::WarpGrid) {
      EvaluateVectorBinding(b, curParams_, tmpVec);
      if (tmpVec.empty()) continue;
      auto& dstVec = (b.property == V2BindingProperty::WarpGrid) ? warpNodeDeltas_[ni] : meshNodeDeltas_[ni];
      if (dstVec.size() != tmpVec.size() || b.combine == V2CombineMode::Override) {
        dstVec = tmpVec;
      } else {
        for (size_t k = 0; k < tmpVec.size(); ++k) {
          dstVec[k] += tmpVec[k];
        }
      }
      continue;
    }

    const float val = EvaluateScalarBinding(b, curParams_);
    auto applyScalar = [&](float& target) {
      if (b.combine == V2CombineMode::Override) target = val;
      else if (b.combine == V2CombineMode::Multiply) target *= val;
      else target += val;
    };
    auto& tr = nodeLocalTransforms_[ni];
    switch (b.property) {
      case V2BindingProperty::TranslateX: applyScalar(tr.x); break;
      case V2BindingProperty::TranslateY: applyScalar(tr.y); break;
      case V2BindingProperty::Rotation: applyScalar(tr.rotation); break;
      case V2BindingProperty::ScaleX: applyScalar(tr.scaleX); break;
      case V2BindingProperty::ScaleY: applyScalar(tr.scaleY); break;
      case V2BindingProperty::Opacity: applyScalar(nodeWorldOpacity_[ni]); break;
      case V2BindingProperty::ZIndexOffset: applyScalar(nodeZOffsets_[ni]); break;
      default: break;
    }
  }

  // Stage 9B: Propagate hierarchical world transforms, visibility, opacity & zOffset in topological order
  for (int idx : topoOrder_) {
    const size_t i = static_cast<size_t>(idx);
    const auto& n = nodes_[i];
    const V2Affine2D localM = V2Affine2D::FromTransform(nodeLocalTransforms_[i], n.pivotX, n.pivotY);
    if (n.parentIndex >= 0) {
      const size_t pi = static_cast<size_t>(n.parentIndex);
      nodeWorldTransforms_[i] = V2Affine2D::Multiply(nodeWorldTransforms_[pi], localM);
      nodeWorldOpacity_[i] = Clamp01(nodeWorldOpacity_[pi] * nodeWorldOpacity_[i]);
      nodeWorldVisible_[i] = (nodeWorldVisible_[pi] && nodeWorldVisible_[i]) ? 1 : 0;
      nodeZOffsets_[i] += nodeZOffsets_[pi];
    } else {
      nodeWorldTransforms_[i] = localM;
      nodeWorldOpacity_[i] = Clamp01(nodeWorldOpacity_[i]);
    }
  }

  // Stage 9C: Emit per-EnginePart states including ancestor warp chains
  for (size_t i = 0; i < nodes_.size(); ++i) {
    const auto& n = nodes_[i];
    if (n.type != V2NodeType::MeshPart || n.enginePartIndex < 0 ||
        static_cast<size_t>(n.enginePartIndex) >= enginePartCount) {
      continue;
    }
    auto& st = outPartStates[static_cast<size_t>(n.enginePartIndex)];
    st.worldTransform = nodeWorldTransforms_[i];
    st.opacity = nodeWorldOpacity_[i];
    st.zIndexOffset = nodeZOffsets_[i];
    st.visible = (nodeWorldVisible_[i] != 0);
    st.meshDeltaXY = meshNodeDeltas_[i];
    st.ancestorWarps.clear();
    int curP = n.parentIndex;
    while (curP >= 0) {
      const auto& pn = nodes_[static_cast<size_t>(curP)];
      if (pn.type == V2NodeType::WarpDeformer && !warpNodeDeltas_[static_cast<size_t>(curP)].empty()) {
        st.ancestorWarps.push_back({
            pn.warpCols,
            pn.warpRows,
            pn.warpBounds,
            &warpNodeDeltas_[static_cast<size_t>(curP)],
        });
      }
      curP = pn.parentIndex;
    }
  }
}

void RigGraphRuntime::DeformVerticesFromState(
    const V2EvaluatedPartState& state,
    const std::vector<float>& baseXY,
    std::vector<float>& outXY) {
  outXY.resize(baseXY.size());
  const size_t vertCount = baseXY.size() / 2;
  const bool hasDelta = (state.meshDeltaXY.size() >= vertCount * 2);

  for (size_t v = 0; v < vertCount; ++v) {
    float x = baseXY[v * 2];
    float y = baseXY[v * 2 + 1];
    if (hasDelta) {
      x += state.meshDeltaXY[v * 2];
      y += state.meshDeltaXY[v * 2 + 1];
    }
    // Apply ancestor warp deformers (nearest -> root)
    for (const auto& w : state.ancestorWarps) {
      if (w.gridDeltaXY) {
        float dx = 0.0f, dy = 0.0f;
        BilinearSampleWarp(w.cols, w.rows, w.bounds, *w.gridDeltaXY, x, y, dx, dy);
        x += dx;
        y += dy;
      }
    }
    // Apply hierarchical world affine transform
    float wx = x, wy = y;
    state.worldTransform.TransformPoint(x, y, wx, wy);
    outXY[v * 2] = wx;
    outXY[v * 2 + 1] = wy;
  }
}

}  // namespace langrig
