#pragma once

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "moc3_native_parser.hpp"

namespace langrig {

struct Moc3MotionMeta {
  std::string id;
  std::string name;
  std::string group;
  std::string file;
  float duration = 0.0f;
  float fps = 30.0f;
  bool loop = false;
  float fadeInSec = 0.35f;
  float fadeOutSec = 0.35f;
};

struct Moc3MotionCurve {
  enum class TargetType { Parameter, PartOpacity, Model };
  struct Segment {
    int type = 0;  // 0=Linear, 1=Bezier, 2=Stepped, 3=InverseStepped
    float t0 = 0.0f;
    float v0 = 0.0f;
    float cx1 = 0.0f;
    float cy1 = 0.0f;
    float cx2 = 0.0f;
    float cy2 = 0.0f;
    float t1 = 0.0f;
    float v1 = 0.0f;
  };

  TargetType target = TargetType::Parameter;
  std::string id;
  int resolvedIndex = -1;  // Parameter index or Part index in NativeMoc3Model
  float fadeInSec = -1.0f;
  float fadeOutSec = -1.0f;
  std::vector<Segment> segments;
};

struct Moc3LoadedMotion {
  Moc3MotionMeta meta;
  bool areBeziersRestricted = true;
  std::vector<Moc3MotionCurve> curves;
  bool loaded = false;
};

class Moc3MotionPlayer {
 public:
  void Clear();
  void RegisterMotions(
      const std::vector<Moc3MotionMeta>& specs,
      const std::filesystem::path& baseDir,
      const moc3_native::NativeMoc3Model& model);

  bool Play(const std::string& motionId, bool overrideLoop = false, bool loopVal = false);
  void Pause();
  void Resume();
  void Stop(bool immediate = false);
  void Seek(float timeSec);
  void SetSpeed(float speed);
  void SetLoop(bool loop);

  // Advances playback and blends active motion curves onto model parameters / part opacities.
  // Returns true if a motion is currently active (playing, paused-with-pose, or fading out).
  // Optional outWrittenParams (sized to model.GetParameterCount()) marks parameters touched by this motion.
  bool Evaluate(
      float dt,
      moc3_native::NativeMoc3Model& model,
      const std::vector<std::string>& eyeBlinkParams,
      const std::vector<std::string>& lipSyncParams,
      std::vector<uint8_t>* outWrittenParams = nullptr);

  // Inspect a registered motion's curve values at time t (used to extract resting PartOpacity & arm pose defaults)
  bool SampleMotionAtTime(
      const std::string& motionId,
      float t,
      const moc3_native::NativeMoc3Model& model,
      std::unordered_map<int, float>& outPartOpacities,
      std::unordered_map<int, float>& outParamValues);
  std::string FindPreferredIdleMotionId(const std::string& explicitIdleId) const;
  std::string FindFirstPartOpacityMotionId(const moc3_native::NativeMoc3Model& model);

  bool HasMotions() const { return !motions_.empty(); }
  bool HasMotionId(const std::string& id) const { return motionIdToIdx_.find(id) != motionIdToIdx_.end(); }
  bool IsActive() const { return activeIdx_ >= 0 && (playing_ || paused_ || fadeWeight_ > 1e-4f); }
  bool IsPlaying() const { return activeIdx_ >= 0 && playing_ && !paused_; }
  std::string GetActiveMotionId() const {
    return (activeIdx_ >= 0 && activeIdx_ < static_cast<int>(motions_.size()))
               ? motions_[static_cast<size_t>(activeIdx_)].meta.id
               : std::string{};
  }
  std::string GetActiveMotionName() const {
    return (activeIdx_ >= 0 && activeIdx_ < static_cast<int>(motions_.size()))
               ? motions_[static_cast<size_t>(activeIdx_)].meta.name
               : std::string{};
  }
  size_t GetMotionCount() const { return motions_.size(); }
  nlohmann::json GetStatusJson() const;

 private:
  bool EnsureLoaded(size_t idx, const moc3_native::NativeMoc3Model& model);
  static float EvalCurve(const Moc3MotionCurve& curve, float t, bool restrictedBeziers);

  std::filesystem::path baseDir_;
  std::unordered_map<std::string, int> paramIdToIdx_;
  std::unordered_map<std::string, int> partIdToIdx_;
  std::vector<Moc3LoadedMotion> motions_;
  std::unordered_map<std::string, size_t> motionIdToIdx_;

  int activeIdx_ = -1;
  bool playing_ = false;
  bool paused_ = false;
  bool loop_ = false;
  bool stopping_ = false;
  float timeSec_ = 0.0f;
  float speed_ = 1.0f;
  float fadeWeight_ = 0.0f;
  float fadeInSec_ = 0.35f;
  float fadeOutSec_ = 0.35f;
};

}  // namespace langrig
