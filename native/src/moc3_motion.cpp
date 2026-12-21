#include "moc3_motion.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>

namespace langrig {

namespace {

float SmoothStep01(float x) {
  const float t = std::clamp(x, 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

float EvalCubicBezier1D(float p0, float p1, float p2, float p3, float u) {
  const float inv = 1.0f - u;
  const float inv2 = inv * inv;
  const float u2 = u * u;
  return inv2 * inv * p0 + 3.0f * inv2 * u * p1 + 3.0f * inv * u2 * p2 + u2 * u * p3;
}

float EvalCubicBezierDeriv(float p0, float p1, float p2, float p3, float u) {
  const float inv = 1.0f - u;
  return 3.0f * inv * inv * (p1 - p0) + 6.0f * inv * u * (p2 - p1) + 3.0f * u * u * (p3 - p2);
}

// Solve Bezier X(u) = targetT for u in [0, 1] using safeguarded Newton-Raphson + bisection fallback.
float SolveBezierU(float t0, float cx1, float cx2, float t1, float targetT) {
  const float span = t1 - t0;
  if (span <= 1e-6f) return 0.0f;
  float u = std::clamp((targetT - t0) / span, 0.0f, 1.0f);
  float lo = 0.0f;
  float hi = 1.0f;
  for (int iter = 0; iter < 8; ++iter) {
    const float x = EvalCubicBezier1D(t0, cx1, cx2, t1, u);
    const float err = x - targetT;
    if (std::fabs(err) < 1e-5f) return u;
    if (err < 0.0f) lo = u;
    else hi = u;
    const float dx = EvalCubicBezierDeriv(t0, cx1, cx2, t1, u);
    if (std::fabs(dx) > 1e-6f) {
      const float next = u - err / dx;
      u = (next > lo && next < hi) ? next : 0.5f * (lo + hi);
    } else {
      u = 0.5f * (lo + hi);
    }
  }
  return u;
}

}  // namespace

void Moc3MotionPlayer::Clear() {
  baseDir_.clear();
  paramIdToIdx_.clear();
  partIdToIdx_.clear();
  motions_.clear();
  motionIdToIdx_.clear();
  activeIdx_ = -1;
  playing_ = false;
  paused_ = false;
  loop_ = false;
  stopping_ = false;
  timeSec_ = 0.0f;
  speed_ = 1.0f;
  fadeWeight_ = 0.0f;
}

void Moc3MotionPlayer::RegisterMotions(
    const std::vector<Moc3MotionMeta>& specs,
    const std::filesystem::path& baseDir,
    const moc3_native::NativeMoc3Model& model) {
  Clear();
  baseDir_ = baseDir;

  const int pCount = model.GetParameterCount();
  for (int i = 0; i < pCount; ++i) {
    paramIdToIdx_[model.GetParameterId(i)] = i;
  }
  const int partCount = model.GetPartCount();
  for (int i = 0; i < partCount; ++i) {
    partIdToIdx_[model.GetPartId(i)] = i;
  }

  motions_.reserve(specs.size());
  for (const auto& sp : specs) {
    if (sp.id.empty() || sp.file.empty()) continue;
    Moc3LoadedMotion lm;
    lm.meta = sp;
    motionIdToIdx_[sp.id] = motions_.size();
    motions_.push_back(std::move(lm));
  }
}

bool Moc3MotionPlayer::EnsureLoaded(size_t idx, const moc3_native::NativeMoc3Model& model) {
  if (idx >= motions_.size()) return false;
  auto& lm = motions_[idx];
  if (lm.loaded) return !lm.curves.empty();

  lm.loaded = true;
  lm.curves.clear();

  std::error_code ec;
  const auto fullPath = baseDir_ / std::filesystem::u8path(lm.meta.file);
  if (!std::filesystem::is_regular_file(fullPath, ec)) return false;

  std::ifstream ifs(fullPath, std::ios::binary);
  if (!ifs) return false;
  std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
  if (raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF &&
      static_cast<unsigned char>(raw[1]) == 0xBB &&
      static_cast<unsigned char>(raw[2]) == 0xBF) {
    raw.erase(0, 3);
  }
  nlohmann::json doc = nlohmann::json::parse(raw, nullptr, false);
  if (doc.is_discarded() || !doc.is_object()) return false;

  if (doc.contains("Meta") && doc["Meta"].is_object()) {
    const auto& meta = doc["Meta"];
    const float dur = meta.value("Duration", lm.meta.duration);
    if (std::isfinite(dur) && dur > 0.0f) lm.meta.duration = dur;
    const float fps = meta.value("Fps", lm.meta.fps);
    if (std::isfinite(fps) && fps > 0.0f) lm.meta.fps = fps;
    if (meta.contains("Loop") && meta["Loop"].is_boolean()) {
      lm.meta.loop = meta["Loop"].get<bool>();
    }
    lm.areBeziersRestricted = meta.value("AreBeziersRestricted", true);
    if (meta.contains("FadeInTime") && meta["FadeInTime"].is_number()) {
      const float fi = meta["FadeInTime"].get<float>();
      if (fi >= 0.0f) lm.meta.fadeInSec = fi;
    }
    if (meta.contains("FadeOutTime") && meta["FadeOutTime"].is_number()) {
      const float fo = meta["FadeOutTime"].get<float>();
      if (fo >= 0.0f) lm.meta.fadeOutSec = fo;
    }
  }

  if (!doc.contains("Curves") || !doc["Curves"].is_array()) return false;

  float inferredMaxT = lm.meta.duration;
  for (const auto& cj : doc["Curves"]) {
    if (!cj.is_object() || !cj.contains("Segments") || !cj["Segments"].is_array()) continue;
    const std::string targetStr = cj.value("Target", "Parameter");
    const std::string idStr = cj.value("Id", "");
    if (idStr.empty()) continue;

    Moc3MotionCurve curve;
    curve.id = idStr;
    if (targetStr == "PartOpacity") {
      curve.target = Moc3MotionCurve::TargetType::PartOpacity;
      auto it = partIdToIdx_.find(idStr);
      curve.resolvedIndex = (it != partIdToIdx_.end()) ? it->second : -1;
    } else if (targetStr == "Model") {
      curve.target = Moc3MotionCurve::TargetType::Model;
      curve.resolvedIndex = -1;
    } else {
      curve.target = Moc3MotionCurve::TargetType::Parameter;
      auto it = paramIdToIdx_.find(idStr);
      if (it == paramIdToIdx_.end()) {
        // Common alias fallback: ParamMouthOpen <-> ParamMouthOpenY
        if (idStr == "ParamMouthOpenY") {
          it = paramIdToIdx_.find("ParamMouthOpen");
        } else if (idStr == "ParamMouthOpen") {
          it = paramIdToIdx_.find("ParamMouthOpenY");
        }
      }
      curve.resolvedIndex = (it != paramIdToIdx_.end()) ? it->second : -1;
    }

    if (cj.contains("FadeInTime") && cj["FadeInTime"].is_number()) {
      curve.fadeInSec = cj["FadeInTime"].get<float>();
    }
    if (cj.contains("FadeOutTime") && cj["FadeOutTime"].is_number()) {
      curve.fadeOutSec = cj["FadeOutTime"].get<float>();
    }

    const auto& segs = cj["Segments"];
    if (segs.size() < 2) continue;

    std::vector<float> vals;
    vals.reserve(segs.size());
    for (const auto& sv : segs) {
      vals.push_back(sv.is_number() ? sv.get<float>() : 0.0f);
    }

    float curT = vals[0];
    float curV = vals[1];
    size_t pos = 2;

    if (pos >= vals.size()) {
      Moc3MotionCurve::Segment s;
      s.type = 0;
      s.t0 = curT;
      s.v0 = curV;
      s.t1 = curT;
      s.v1 = curV;
      curve.segments.push_back(s);
    }

    while (pos < vals.size()) {
      const int segType = static_cast<int>(std::lround(vals[pos++]));
      Moc3MotionCurve::Segment s;
      s.type = segType;
      s.t0 = curT;
      s.v0 = curV;
      if (segType == 1) {
        if (pos + 5 >= vals.size()) break;
        s.cx1 = vals[pos++];
        s.cy1 = vals[pos++];
        s.cx2 = vals[pos++];
        s.cy2 = vals[pos++];
        s.t1 = vals[pos++];
        s.v1 = vals[pos++];
      } else {
        // Linear (0), Stepped (2), InverseStepped (3)
        if (pos + 1 >= vals.size()) break;
        s.t1 = vals[pos++];
        s.v1 = vals[pos++];
      }
      curT = s.t1;
      curV = s.v1;
      if (curT > inferredMaxT) inferredMaxT = curT;
      curve.segments.push_back(s);
    }

    if (!curve.segments.empty()) {
      lm.curves.push_back(std::move(curve));
    }
  }

  if (lm.meta.duration <= 0.0f) {
    lm.meta.duration = std::max(0.1f, inferredMaxT);
  }
  (void)model;
  return !lm.curves.empty();
}

float Moc3MotionPlayer::EvalCurve(
    const Moc3MotionCurve& curve, float t, bool restrictedBeziers) {
  if (curve.segments.empty()) return 0.0f;
  if (t <= curve.segments.front().t0) return curve.segments.front().v0;
  if (t >= curve.segments.back().t1) return curve.segments.back().v1;

  // Binary search for segment containing t
  size_t lo = 0;
  size_t hi = curve.segments.size();
  while (lo + 1 < hi) {
    const size_t mid = lo + ((hi - lo) >> 1);
    if (curve.segments[mid].t0 <= t) {
      lo = mid;
    } else {
      hi = mid;
    }
  }
  const auto& s = curve.segments[lo];
  const float span = s.t1 - s.t0;
  if (span <= 1e-6f) return s.v1;
  const float alpha = std::clamp((t - s.t0) / span, 0.0f, 1.0f);

  switch (s.type) {
    case 1: {
      // Cubic Bezier: Cubism Restricted Bezier uses linear time parameter u=alpha;
      // unrestricted Bezier solves X(u)=t exactly.
      const float u = restrictedBeziers ? alpha : SolveBezierU(s.t0, s.cx1, s.cx2, s.t1, t);
      return EvalCubicBezier1D(s.v0, s.cy1, s.cy2, s.v1, u);
    }
    case 2:  // Stepped
      return (t < s.t1) ? s.v0 : s.v1;
    case 3:  // InverseStepped
      return (t > s.t0) ? s.v1 : s.v0;
    default:  // Linear (0)
      return s.v0 + (s.v1 - s.v0) * alpha;
  }
}

bool Moc3MotionPlayer::Play(const std::string& motionId, bool overrideLoop, bool loopVal) {
  auto it = motionIdToIdx_.find(motionId);
  if (it == motionIdToIdx_.end()) return false;
  const int nextIdx = static_cast<int>(it->second);
  activeIdx_ = nextIdx;
  playing_ = true;
  paused_ = false;
  stopping_ = false;
  timeSec_ = 0.0f;
  const auto& m = motions_[static_cast<size_t>(nextIdx)].meta;
  loop_ = overrideLoop ? loopVal : m.loop;
  fadeInSec_ = std::clamp(m.fadeInSec, 0.0f, 3.0f);
  fadeOutSec_ = std::clamp(m.fadeOutSec, 0.0f, 3.0f);
  fadeWeight_ = (fadeInSec_ <= 1e-4f) ? 1.0f : 0.0f;
  return true;
}

void Moc3MotionPlayer::Pause() {
  if (activeIdx_ >= 0 && playing_) {
    paused_ = true;
  }
}

void Moc3MotionPlayer::Resume() {
  if (activeIdx_ >= 0 && playing_) {
    paused_ = false;
    stopping_ = false;
  }
}

void Moc3MotionPlayer::Stop(bool immediate) {
  if (activeIdx_ < 0) return;
  if (immediate || fadeOutSec_ <= 1e-4f || fadeWeight_ <= 1e-4f) {
    activeIdx_ = -1;
    playing_ = false;
    paused_ = false;
    stopping_ = false;
    timeSec_ = 0.0f;
    fadeWeight_ = 0.0f;
  } else {
    stopping_ = true;
    paused_ = false;
  }
}

void Moc3MotionPlayer::Seek(float timeSec) {
  if (activeIdx_ < 0 || activeIdx_ >= static_cast<int>(motions_.size())) return;
  const float dur = std::max(0.01f, motions_[static_cast<size_t>(activeIdx_)].meta.duration);
  timeSec_ = std::clamp(timeSec, 0.0f, dur);
}

void Moc3MotionPlayer::SetSpeed(float speed) {
  if (std::isfinite(speed)) {
    speed_ = std::clamp(speed, 0.1f, 3.0f);
  }
}

void Moc3MotionPlayer::SetLoop(bool loop) {
  loop_ = loop;
}

bool Moc3MotionPlayer::Evaluate(
    float dt,
    moc3_native::NativeMoc3Model& model,
    const std::vector<std::string>& eyeBlinkParams,
    const std::vector<std::string>& lipSyncParams,
    std::vector<uint8_t>* outWrittenParams) {
  if (activeIdx_ < 0 || activeIdx_ >= static_cast<int>(motions_.size())) return false;
  if (!EnsureLoaded(static_cast<size_t>(activeIdx_), model)) {
    Stop(true);
    return false;
  }

  const auto& lm = motions_[static_cast<size_t>(activeIdx_)];
  const float dur = std::max(0.01f, lm.meta.duration);
  const float safeDt = std::clamp(dt, 0.0f, 0.1f);

  if (stopping_) {
    const float step = (fadeOutSec_ > 1e-4f) ? (safeDt / fadeOutSec_) : 1.0f;
    fadeWeight_ = std::max(0.0f, fadeWeight_ - step);
    if (fadeWeight_ <= 1e-4f) {
      Stop(true);
      return false;
    }
  } else if (playing_ && !paused_) {
    timeSec_ += safeDt * speed_;
    if (timeSec_ >= dur) {
      if (loop_) {
        timeSec_ = std::fmod(timeSec_, dur);
      } else {
        timeSec_ = dur;
        stopping_ = true;
      }
    }
    // Smooth fade-in and natural tail fade-out for non-looping clips
    float inW = (fadeInSec_ > 1e-4f) ? std::clamp(timeSec_ / fadeInSec_, 0.0f, 1.0f) : 1.0f;
    float outW = 1.0f;
    if (!loop_ && fadeOutSec_ > 1e-4f && dur > fadeOutSec_) {
      const float remain = std::max(0.0f, dur - timeSec_);
      if (remain < fadeOutSec_) {
        outW = std::clamp(remain / fadeOutSec_, 0.0f, 1.0f);
      }
    }
    fadeWeight_ = SmoothStep01(std::min(inW, outW));
  } else if (paused_) {
    if (fadeWeight_ <= 1e-4f) fadeWeight_ = 1.0f;
  }

  const float globalW = std::clamp(fadeWeight_, 0.0f, 1.0f);
  if (globalW <= 1e-5f) return true;

  float* pVals = model.GetParameterValues();
  const int pCount = model.GetParameterCount();
  float* partOps = model.GetPartOpacities();
  const int partCount = model.GetPartCount();

  for (const auto& curve : lm.curves) {
    float curveW = globalW;
    if (!stopping_ && curve.fadeInSec >= 0.0f) {
      const float cwIn = (curve.fadeInSec > 1e-4f)
                             ? SmoothStep01(timeSec_ / curve.fadeInSec)
                             : 1.0f;
      curveW = std::min(curveW, cwIn);
    }
    if (!loop_ && curve.fadeOutSec >= 0.0f && dur > curve.fadeOutSec) {
      const float remain = std::max(0.0f, dur - timeSec_);
      if (remain < curve.fadeOutSec) {
        const float cwOut = (curve.fadeOutSec > 1e-4f)
                                ? SmoothStep01(remain / curve.fadeOutSec)
                                : 1.0f;
        curveW = std::min(curveW, cwOut);
      }
    }

    const float val = EvalCurve(curve, timeSec_, lm.areBeziersRestricted);
    if (!std::isfinite(val)) continue;

    if (curve.target == Moc3MotionCurve::TargetType::Parameter) {
      if (pVals && curve.resolvedIndex >= 0 && curve.resolvedIndex < pCount) {
        const float cur = pVals[curve.resolvedIndex];
        pVals[curve.resolvedIndex] = cur + (val - cur) * curveW;
        if (outWrittenParams && static_cast<size_t>(curve.resolvedIndex) < outWrittenParams->size()) {
          (*outWrittenParams)[static_cast<size_t>(curve.resolvedIndex)] = 1;
        }
      }
    } else if (curve.target == Moc3MotionCurve::TargetType::PartOpacity) {
      if (partOps && curve.resolvedIndex >= 0 && curve.resolvedIndex < partCount) {
        const float cur = partOps[curve.resolvedIndex];
        partOps[curve.resolvedIndex] = std::clamp(cur + (val - cur) * curveW, 0.0f, 1.0f);
      }
    } else if (curve.target == Moc3MotionCurve::TargetType::Model) {
      if (curve.id == "EyeBlink" && pVals) {
        const auto applyBlink = [&](const std::string& pid) {
          auto it = paramIdToIdx_.find(pid);
          if (it != paramIdToIdx_.end() && it->second >= 0 && it->second < pCount) {
            const float cur = pVals[it->second];
            pVals[it->second] = cur + (cur * val - cur) * curveW;
          }
        };
        if (!eyeBlinkParams.empty()) {
          for (const auto& bp : eyeBlinkParams) applyBlink(bp);
        } else {
          applyBlink("ParamEyeLOpen");
          applyBlink("ParamEyeROpen");
        }
      } else if (curve.id == "LipSync" && pVals) {
        const auto applyLip = [&](const std::string& pid) {
          auto it = paramIdToIdx_.find(pid);
          if (it != paramIdToIdx_.end() && it->second >= 0 && it->second < pCount) {
            pVals[it->second] += val * curveW;
          }
        };
        if (!lipSyncParams.empty()) {
          for (const auto& lp : lipSyncParams) applyLip(lp);
        } else {
          applyLip("ParamMouthOpenY");
          applyLip("ParamMouthOpen");
        }
      }
    }
  }

  return true;
}

bool Moc3MotionPlayer::SampleMotionAtTime(
    const std::string& motionId,
    float t,
    const moc3_native::NativeMoc3Model& model,
    std::unordered_map<int, float>& outPartOpacities,
    std::unordered_map<int, float>& outParamValues) {
  outPartOpacities.clear();
  outParamValues.clear();
  auto it = motionIdToIdx_.find(motionId);
  if (it == motionIdToIdx_.end()) return false;
  if (!EnsureLoaded(it->second, model)) return false;

  const auto& lm = motions_[it->second];
  for (const auto& curve : lm.curves) {
    const float val = EvalCurve(curve, t, lm.areBeziersRestricted);
    if (!std::isfinite(val)) continue;
    if (curve.target == Moc3MotionCurve::TargetType::PartOpacity) {
      if (curve.resolvedIndex >= 0) {
        outPartOpacities[curve.resolvedIndex] = std::clamp(val, 0.0f, 1.0f);
      }
    } else if (curve.target == Moc3MotionCurve::TargetType::Parameter) {
      if (curve.resolvedIndex >= 0) {
        outParamValues[curve.resolvedIndex] = val;
      }
    }
  }
  return true;
}

std::string Moc3MotionPlayer::FindPreferredIdleMotionId(const std::string& explicitIdleId) const {
  auto toLower = [](std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    return s;
  };
  auto looksLikeNamedIdle = [&](const Moc3LoadedMotion& lm) -> bool {
    const std::string idLow = toLower(lm.meta.id);
    const std::string nameLow = toLower(lm.meta.name);
    const std::string fileLow = toLower(lm.meta.file);
    return idLow.find("idle") != std::string::npos ||
           nameLow.find("idle") != std::string::npos ||
           fileLow.find("idle") != std::string::npos;
  };
  // If explicit idle looks like a one-shot emotion (e.g. Shock saved in vtube.json) while a genuine
  // *idle* clip exists, prefer the genuine *idle* clip.
  if (!explicitIdleId.empty()) {
    auto it = motionIdToIdx_.find(explicitIdleId);
    if (it != motionIdToIdx_.end()) {
      const auto& ex = motions_[it->second];
      const std::string exLow = toLower(ex.meta.id + " " + ex.meta.name);
      const bool looksEmote =
          exLow.find("shock") != std::string::npos ||
          exLow.find("angry") != std::string::npos ||
          exLow.find("cry") != std::string::npos;
      if (!looksEmote) {
        return explicitIdleId;
      }
      for (const auto& lm : motions_) {
        if (looksLikeNamedIdle(lm)) return lm.meta.id;
      }
      return explicitIdleId;
    }
  }
  for (const auto& lm : motions_) {
    if (looksLikeNamedIdle(lm)) return lm.meta.id;
  }
  for (const auto& lm : motions_) {
    if (toLower(lm.meta.group) == "idle") return lm.meta.id;
  }
  return {};
}

std::string Moc3MotionPlayer::FindFirstPartOpacityMotionId(const moc3_native::NativeMoc3Model& model) {
  for (size_t i = 0; i < motions_.size(); ++i) {
    if (!EnsureLoaded(i, model)) continue;
    for (const auto& c : motions_[i].curves) {
      if (c.target == Moc3MotionCurve::TargetType::PartOpacity && c.resolvedIndex >= 0) {
        return motions_[i].meta.id;
      }
    }
  }
  return {};
}

nlohmann::json Moc3MotionPlayer::GetStatusJson() const {
  nlohmann::json list = nlohmann::json::array();
  for (const auto& lm : motions_) {
    list.push_back({
        {"id", lm.meta.id},
        {"name", lm.meta.name},
        {"group", lm.meta.group},
        {"file", lm.meta.file},
        {"duration", std::round(lm.meta.duration * 100.0f) / 100.0f},
        {"fps", lm.meta.fps},
        {"loop", lm.meta.loop},
    });
  }
  std::string activeId;
  std::string activeName;
  float duration = 0.0f;
  if (activeIdx_ >= 0 && activeIdx_ < static_cast<int>(motions_.size())) {
    activeId = motions_[static_cast<size_t>(activeIdx_)].meta.id;
    activeName = motions_[static_cast<size_t>(activeIdx_)].meta.name;
    duration = motions_[static_cast<size_t>(activeIdx_)].meta.duration;
  }
  return {
      {"hasMotions", !motions_.empty()},
      {"motionCount", static_cast<int>(motions_.size())},
      {"activeMotion", activeId},
      {"activeMotionName", activeName},
      {"playing", playing_ && !paused_ && !stopping_},
      {"paused", paused_},
      {"loop", loop_},
      {"timeSec", std::round(timeSec_ * 100.0f) / 100.0f},
      {"duration", std::round(duration * 100.0f) / 100.0f},
      {"speed", speed_},
      {"motions", list},
  };
}

}  // namespace langrig
