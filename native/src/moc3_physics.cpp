#include "moc3_physics.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <unordered_map>

namespace langrig {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kEps = 1e-6f;

int ParseAxisType(const std::string& s) {
  if (s == "X" || s == "x") return 0;
  if (s == "Y" || s == "y") return 1;
  return 2;  // Angle
}

float NormalizeInputValue(
    float value,
    float minVal,
    float maxVal,
    float defaultVal,
    float normMin,
    float normMax,
    float normDefault,
    bool isInverted) {
  float clamped = std::clamp(value, minVal, maxVal);
  const float maxRange = maxVal - defaultVal;
  const float minRange = defaultVal - minVal;
  const float normMaxRange = normMax - normDefault;
  const float normMinRange = normDefault - normMin;

  float result = normDefault;
  const float delta = clamped - defaultVal;
  if (delta > kEps && maxRange > kEps) {
    result = normDefault + (delta / maxRange) * normMaxRange;
  } else if (delta < -kEps && minRange > kEps) {
    result = normDefault + (delta / minRange) * normMinRange;
  }
  return isInverted ? -result : result;
}

// Cubism Physics DirectionToRadian(from, to):
// In downward-positive physics space where rest vector is (0, +1), swinging RIGHT (+X) gives
// positive radian and swinging LEFT (-X) gives negative radian (q2 - q1, matching CubismPhysics).
float DirectionToRadian(float fromX, float fromY, float toX, float toY) {
  const float q1 = std::atan2(toY, toX);
  const float q2 = std::atan2(fromY, fromX);
  float ret = q2 - q1;
  while (ret < -kPi) ret += 2.0f * kPi;
  while (ret > kPi) ret -= 2.0f * kPi;
  return ret;
}

// Standard 2D signed rotation angle from (fromX, fromY) to (toX, toY) for (x*cos - y*sin, x*sin + y*cos).
float SignedAngle2D(float fromX, float fromY, float toX, float toY) {
  const float q1 = std::atan2(toY, toX);
  const float q2 = std::atan2(fromY, fromX);
  float ret = q1 - q2;
  while (ret < -kPi) ret += 2.0f * kPi;
  while (ret > kPi) ret -= 2.0f * kPi;
  return ret;
}

}  // namespace

void Moc3PhysicsSolver::Clear() {
  rigs_.clear();
  fps_ = 30.0f;
  gravityX_ = 0.0f;
  gravityY_ = -1.0f;
  windX_ = 0.0f;
  windY_ = 0.0f;
  currentRemainTime_ = 0.0f;
}

void Moc3PhysicsSolver::SetOverrideFps(float fps) {
  if (std::isfinite(fps) && fps >= 15.0f && fps <= 240.0f) {
    fps_ = fps;
  }
}

void Moc3PhysicsSolver::Reset() {
  currentRemainTime_ = 0.0f;
  for (auto& rig : rigs_) {
    for (auto& p : rig.particles) {
      p.posX = p.initialX;
      p.posY = p.initialY;
      p.lastPosX = p.initialX;
      p.lastPosY = p.initialY;
      p.velX = 0.0f;
      p.velY = 0.0f;
      p.forceX = 0.0f;
      p.forceY = 0.0f;
      p.lastGravityX = 0.0f;
      p.lastGravityY = 1.0f;
    }
    for (auto& out : rig.outputs) {
      out.valueBelowMinimum = 0.0f;
      out.valueExceededMaximum = 0.0f;
      out.prevOutVal = 0.0f;
      out.currOutVal = 0.0f;
      out.hasEvaluated = false;
    }
  }
}

bool Moc3PhysicsSolver::LoadFromFile(
    const std::filesystem::path& physics3Path,
    const moc3_native::NativeMoc3Model& model) {
  Clear();
  std::error_code ec;
  if (!std::filesystem::is_regular_file(physics3Path, ec)) return false;
  std::ifstream ifs(physics3Path, std::ios::binary);
  if (!ifs) return false;
  nlohmann::json j = nlohmann::json::parse(ifs, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return false;
  return LoadFromJson(j, model);
}

bool Moc3PhysicsSolver::LoadFromJson(
    const nlohmann::json& j,
    const moc3_native::NativeMoc3Model& model) {
  Clear();
  if (!j.is_object()) return false;

  std::unordered_map<std::string, int> paramMap;
  const int pCount = model.GetParameterCount();
  paramMap.reserve(static_cast<size_t>(pCount));
  for (int i = 0; i < pCount; ++i) {
    paramMap[model.GetParameterId(i)] = i;
  }

  if (j.contains("Meta") && j["Meta"].is_object()) {
    const auto& meta = j["Meta"];
    // Cubism 3.0-4.1 .physics3.json omits Meta.Fps and expects 30 FPS (matching VTS Live2DPhysicsFPS=3).
    // Cubism 4.2+ / 5.x explicitly writes Meta.Fps (e.g. 60).
    const float rawFps = meta.value("Fps", 0.0f);
    fps_ = (rawFps > 0.0f) ? std::clamp(rawFps, 15.0f, 240.0f) : 30.0f;
    if (meta.contains("EffectiveForces") && meta["EffectiveForces"].is_object()) {
      const auto& ef = meta["EffectiveForces"];
      if (ef.contains("Gravity") && ef["Gravity"].is_object()) {
        gravityX_ = ef["Gravity"].value("X", 0.0f);
        gravityY_ = ef["Gravity"].value("Y", -1.0f);
      }
      if (ef.contains("Wind") && ef["Wind"].is_object()) {
        windX_ = ef["Wind"].value("X", 0.0f);
        windY_ = ef["Wind"].value("Y", 0.0f);
      }
    }
  }

  if (!j.contains("PhysicsSettings") || !j["PhysicsSettings"].is_array()) {
    return false;
  }

  for (const auto& s : j["PhysicsSettings"]) {
    if (!s.is_object()) continue;
    SubRig rig;
    rig.id = s.value("Id", "");

    if (s.contains("Normalization") && s["Normalization"].is_object()) {
      const auto& norm = s["Normalization"];
      if (norm.contains("Position") && norm["Position"].is_object()) {
        rig.normPos.minimum = norm["Position"].value("Minimum", -10.0f);
        rig.normPos.maximum = norm["Position"].value("Maximum", 10.0f);
        rig.normPos.defaultVal = norm["Position"].value("Default", 0.0f);
      }
      if (norm.contains("Angle") && norm["Angle"].is_object()) {
        rig.normAngle.minimum = norm["Angle"].value("Minimum", -10.0f);
        rig.normAngle.maximum = norm["Angle"].value("Maximum", 10.0f);
        rig.normAngle.defaultVal = norm["Angle"].value("Default", 0.0f);
      }
    }

    if (s.contains("Input") && s["Input"].is_array()) {
      float vertInputW = 0.0f;
      float horizInputW = 0.0f;
      for (const auto& inp : s["Input"]) {
        if (!inp.is_object()) continue;
        std::string srcId;
        if (inp.contains("Source") && inp["Source"].is_object()) {
          srcId = inp["Source"].value("Id", "");
        }
        auto it = paramMap.find(srcId);
        if (it == paramMap.end()) continue;
        InputEntry e;
        e.paramIndex = it->second;
        e.weight = inp.value("Weight", 0.0f);
        e.type = ParseAxisType(inp.value("Type", "X"));
        e.reflect = inp.value("Reflect", false);
        rig.inputs.push_back(e);

        std::string low = srcId;
        for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        const bool isVertParam =
            low.find("angley") != std::string::npos ||
            low.find("angle_y") != std::string::npos ||
            low.find("posy") != std::string::npos ||
            low.find("positiony") != std::string::npos ||
            low.find("breath") != std::string::npos;
        if (isVertParam) {
          vertInputW += std::fabs(e.weight);
        } else {
          horizInputW += std::fabs(e.weight);
        }
      }
      rig.isVerticalChain = (vertInputW > horizInputW + 1e-3f);
    }

    if (s.contains("Vertices") && s["Vertices"].is_array()) {
      for (const auto& v : s["Vertices"]) {
        if (!v.is_object()) continue;
        Particle pt;
        if (v.contains("Position") && v["Position"].is_object()) {
          pt.initialX = v["Position"].value("X", 0.0f);
          pt.initialY = v["Position"].value("Y", 0.0f);
        }
        pt.posX = pt.lastPosX = pt.initialX;
        pt.posY = pt.lastPosY = pt.initialY;
        pt.mobility = std::clamp(v.value("Mobility", 1.0f), 0.0f, 2.0f);
        pt.delay = std::max(0.01f, v.value("Delay", 1.0f));
        pt.acceleration = std::max(0.0f, v.value("Acceleration", 1.0f));
        pt.radius = std::max(0.0f, v.value("Radius", 0.0f));
        rig.particles.push_back(pt);
      }
    }

    if (s.contains("Output") && s["Output"].is_array()) {
      for (const auto& out : s["Output"]) {
        if (!out.is_object()) continue;
        std::string dstId;
        if (out.contains("Destination") && out["Destination"].is_object()) {
          dstId = out["Destination"].value("Id", "");
        }
        auto it = paramMap.find(dstId);
        if (it == paramMap.end()) continue;
        OutputEntry e;
        e.paramIndex = it->second;
        e.vertexIndex = out.value("VertexIndex", 1);
        e.scale = out.value("Scale", 1.0f);
        e.weight = out.value("Weight", 100.0f);
        e.type = ParseAxisType(out.value("Type", "Angle"));
        e.reflect = out.value("Reflect", false);
        if (e.vertexIndex >= 1 && e.vertexIndex < static_cast<int>(rig.particles.size())) {
          rig.outputs.push_back(e);
        }
      }
    }

    if (rig.particles.size() >= 2 && !rig.outputs.empty()) {
      rigs_.push_back(std::move(rig));
    }
  }

  Reset();
  return !rigs_.empty();
}

void Moc3PhysicsSolver::Evaluate(
    float dt,
    moc3_native::NativeMoc3Model& model,
    float globalIntensity,
    float dragForceX,
    float dragForceY) {
  if (rigs_.empty() || globalIntensity <= 0.0f) return;
  const float safeDt = std::clamp(dt, 0.0f, 0.05f);
  if (safeDt <= 0.0f) return;

  float* paramVals = model.GetParameterValues();
  const int pCount = model.GetParameterCount();
  if (!paramVals || pCount <= 0) return;

  // Fixed-timestep sub-stepping (matches CubismPhysics fps-independent stability)
  const float stepDt = (fps_ > 0.0f) ? (1.0f / fps_) : (1.0f / 30.0f);
  currentRemainTime_ += safeDt;
  int subSteps = 0;
  constexpr int kMaxSubSteps = 5;

  // Invert gravity Y to match Cubism's downward-positive physics space (default Gravity={0,-1} -> {0,+1})
  const float baseGravX = gravityX_;
  const float baseGravY = -gravityY_;

  auto computeRawOutput = [&](const SubRig& rig, const OutputEntry& out) -> float {
    const auto& pts = rig.particles;
    const int vi = out.vertexIndex;
    if (vi < 1 || vi >= static_cast<int>(pts.size())) return 0.0f;
    const auto& pPrev = pts[static_cast<size_t>(vi - 1)];
    const auto& pCur = pts[static_cast<size_t>(vi)];

    float outVal = 0.0f;
    if (out.type == 0) {
      outVal = (pCur.posX - pPrev.posX) - (pCur.initialX - pPrev.initialX);
    } else if (out.type == 1) {
      outVal = (pCur.posY - pPrev.posY) - (pCur.initialY - pPrev.initialY);
    } else {
      float parentDirX = 0.0f;
      float parentDirY = 1.0f;
      if (vi >= 2) {
        const auto& pGrand = pts[static_cast<size_t>(vi - 2)];
        parentDirX = pPrev.posX - pGrand.posX;
        parentDirY = pPrev.posY - pGrand.posY;
      } else {
        parentDirX = pCur.initialX - pPrev.initialX;
        parentDirY = pCur.initialY - pPrev.initialY;
        if (std::hypot(parentDirX, parentDirY) < kEps) {
          parentDirX = 0.0f;
          parentDirY = 1.0f;
        }
      }
      const float curDirX = pCur.posX - pPrev.posX;
      const float curDirY = pCur.posY - pPrev.posY;
      outVal = DirectionToRadian(parentDirX, parentDirY, curDirX, curDirY);
    }
    if (out.reflect) outVal = -outVal;
    return outVal;
  };

  while (currentRemainTime_ >= stepDt && subSteps < kMaxSubSteps) {
    currentRemainTime_ -= stepDt;
    ++subSteps;

    for (auto& rig : rigs_) {
      float totalTransX = 0.0f;
      float totalTransY = 0.0f;
      float totalAngleDeg = 0.0f;

      for (const auto& inp : rig.inputs) {
        if (inp.paramIndex < 0 || inp.paramIndex >= pCount) continue;
        const float w = inp.weight * 0.01f;
        const float val = paramVals[inp.paramIndex];
        const float pMin = model.GetParameterMin(inp.paramIndex);
        const float pMax = model.GetParameterMax(inp.paramIndex);
        const float pDef = model.GetParameterDefault(inp.paramIndex);
        if (inp.type == 0) {
          totalTransX += NormalizeInputValue(
                             val, pMin, pMax, pDef,
                             rig.normPos.minimum, rig.normPos.maximum, rig.normPos.defaultVal,
                             inp.reflect) *
                         w;
        } else if (inp.type == 1) {
          totalTransY += NormalizeInputValue(
                             val, pMin, pMax, pDef,
                             rig.normPos.minimum, rig.normPos.maximum, rig.normPos.defaultVal,
                             inp.reflect) *
                         w;
        } else {
          totalAngleDeg += NormalizeInputValue(
                               val, pMin, pMax, pDef,
                               rig.normAngle.minimum, rig.normAngle.maximum, rig.normAngle.defaultVal,
                               inp.reflect) *
                           w;
        }
      }

      // Rotate translation by -totalAngleDeg (matches CubismPhysics)
      const float rad = -totalAngleDeg * kDegToRad;
      const float cosA = std::cos(rad);
      const float sinA = std::sin(rad);
      const float rotX = totalTransX * cosA - totalTransY * sinA;
      const float rotY = totalTransX * sinA + totalTransY * cosA;

      auto& pts = rig.particles;
      pts[0].posX = rotX;
      pts[0].posY = rotY;

      // Effective gravity rotated by totalAngleDeg in head-local Y-down space:
      // Head tilting RIGHT (+totalAngleDeg) shifts world gravity LEFT (-X, +Y).
      const float gRad = totalAngleDeg * kDegToRad;
      const float gCos = std::cos(gRad);
      const float gSin = std::sin(gRad);
      float curGravX = baseGravX * gCos - baseGravY * gSin;
      float curGravY = baseGravX * gSin + baseGravY * gCos;
      const float gLen = std::hypot(curGravX, curGravY);
      if (gLen > kEps) {
        curGravX /= gLen;
        curGravY /= gLen;
      }

      constexpr float kAirResistance = 5.0f;
      const float rigDragX = rig.isVerticalChain ? dragForceY : dragForceX;
      const float rigDragY = rig.isVerticalChain ? 0.0f : (dragForceY * 0.42f);
      for (size_t i = 1; i < pts.size(); ++i) {
        auto& prev = pts[i - 1];
        auto& cur = pts[i];

        const float effForceY = std::max(0.25f * cur.acceleration, (curGravY + rigDragY) * cur.acceleration);
        cur.forceX = (curGravX + rigDragX) * cur.acceleration + windX_;
        cur.forceY = effForceY + windY_;

        cur.lastPosX = cur.posX;
        cur.lastPosY = cur.posY;

        const float delayStep = cur.delay * stepDt * 30.0f;
        const float dirRad = SignedAngle2D(cur.lastGravityX, cur.lastGravityY, curGravX, curGravY) / kAirResistance;
        const float dCos = std::cos(dirRad);
        const float dSin = std::sin(dirRad);

        float relX = cur.posX - prev.posX;
        float relY = cur.posY - prev.posY;
        const float rotRelX = relX * dCos - relY * dSin;
        const float rotRelY = relX * dSin + relY * dCos;

        cur.posX = prev.posX + rotRelX + cur.velX * delayStep + cur.forceX * delayStep * delayStep;
        cur.posY = prev.posY + rotRelY + cur.velY * delayStep + cur.forceY * delayStep * delayStep;

        float dx = cur.posX - prev.posX;
        float dy = cur.posY - prev.posY;
        const float dist = std::hypot(dx, dy);
        if (dist > kEps) {
          dx /= dist;
          dy /= dist;
        } else {
          dx = 0.0f;
          dy = 1.0f;
        }

        cur.posX = prev.posX + dx * cur.radius;
        cur.posY = prev.posY + dy * cur.radius;

        if (std::fabs(cur.posX) < 1e-4f) cur.posX = 0.0f;
        if (std::fabs(cur.posY) < 1e-4f) cur.posY = 0.0f;

        if (delayStep > kEps) {
          cur.velX = ((cur.posX - cur.lastPosX) / delayStep) * cur.mobility;
          cur.velY = ((cur.posY - cur.lastPosY) / delayStep) * cur.mobility;
        } else {
          cur.velX = 0.0f;
          cur.velY = 0.0f;
        }

        cur.lastGravityX = curGravX;
        cur.lastGravityY = curGravY;
      }

      for (auto& out : rig.outputs) {
        const float nextVal = computeRawOutput(rig, out);
        if (!out.hasEvaluated) {
          out.prevOutVal = nextVal;
          out.currOutVal = nextVal;
          out.hasEvaluated = true;
        } else {
          out.prevOutVal = out.currOutVal;
          out.currOutVal = nextVal;
        }
      }
    }
  }
  if (currentRemainTime_ > stepDt * 2.0f) {
    currentRemainTime_ = 0.0f;
  }

  // Smooth sub-step output interpolation so 30Hz Cubism physics renders silk-smooth at 60/120/144/240 FPS
  const float interpAlpha = std::clamp(currentRemainTime_ / stepDt, 0.0f, 1.0f);

  // Write particle chain results to output parameters
  for (auto& rig : rigs_) {
    for (auto& out : rig.outputs) {
      if (out.paramIndex < 0 || out.paramIndex >= pCount) continue;
      const float rawVal = out.hasEvaluated
                               ? (out.prevOutVal + (out.currOutVal - out.prevOutVal) * interpAlpha)
                               : computeRawOutput(rig, out);
      const float outVal = rawVal * out.scale * globalIntensity;

      const float pMin = model.GetParameterMin(out.paramIndex);
      const float pMax = model.GetParameterMax(out.paramIndex);
      const float w = std::clamp(out.weight * 0.01f, 0.0f, 1.0f);
      const float blended = paramVals[out.paramIndex] * (1.0f - w) + outVal * w;
      paramVals[out.paramIndex] = std::clamp(blended, pMin, pMax);
    }
  }
}

}  // namespace langrig
