#pragma once

// Pure C++20 Cubism .physics3.json Multi-Group Pendulum Physics Solver.
// Implements the open .physics3.json JSON schema (PhysicsSettings / Input / Output / Vertices / Normalization)
// with ZERO proprietary SDK headers, libs, or DLLs.

#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "moc3_native_parser.hpp"

namespace langrig {

class Moc3PhysicsSolver {
 public:
  bool LoadFromFile(const std::filesystem::path& physics3Path, const moc3_native::NativeMoc3Model& model);
  bool LoadFromJson(const nlohmann::json& j, const moc3_native::NativeMoc3Model& model);
  void Clear();
  void Reset();

  bool IsLoaded() const { return !rigs_.empty(); }
  size_t GetGroupCount() const { return rigs_.size(); }
  void SetOverrideFps(float fps);

  // Advances spring-pendulum simulation by dt seconds and writes physics outputs into model parameters.
  // Optional dragForceX / dragForceY inject VTS-style dragging physics inertia & trailing wind.
  void Evaluate(
      float dt,
      moc3_native::NativeMoc3Model& model,
      float globalIntensity = 1.0f,
      float dragForceX = 0.0f,
      float dragForceY = 0.0f);

 private:
  struct NormalizationAxis {
    float minimum = -10.0f;
    float maximum = 10.0f;
    float defaultVal = 0.0f;
  };

  struct InputEntry {
    int paramIndex = -1;
    float weight = 0.0f;
    int type = 0;  // 0 = X, 1 = Y, 2 = Angle
    bool reflect = false;
  };

  struct OutputEntry {
    int paramIndex = -1;
    int vertexIndex = 1;
    float scale = 1.0f;
    float weight = 100.0f;
    int type = 2;  // 0 = X, 1 = Y, 2 = Angle
    bool reflect = false;
    float valueBelowMinimum = 0.0f;
    float valueExceededMaximum = 0.0f;
    float prevOutVal = 0.0f;
    float currOutVal = 0.0f;
    bool hasEvaluated = false;
  };

  struct Particle {
    float initialX = 0.0f;
    float initialY = 0.0f;
    float posX = 0.0f;
    float posY = 0.0f;
    float lastPosX = 0.0f;
    float lastPosY = 0.0f;
    float velX = 0.0f;
    float velY = 0.0f;
    float forceX = 0.0f;
    float forceY = 0.0f;
    float lastGravityX = 0.0f;
    float lastGravityY = 1.0f;
    float mobility = 1.0f;
    float delay = 1.0f;
    float acceleration = 1.0f;
    float radius = 0.0f;
  };

  struct SubRig {
    std::string id;
    bool isVerticalChain = false;
    NormalizationAxis normPos;
    NormalizationAxis normAngle;
    std::vector<InputEntry> inputs;
    std::vector<OutputEntry> outputs;
    std::vector<Particle> particles;
  };

  float fps_ = 30.0f;
  float gravityX_ = 0.0f;
  float gravityY_ = -1.0f;
  float windX_ = 0.0f;
  float windY_ = 0.0f;
  float currentRemainTime_ = 0.0f;
  std::vector<SubRig> rigs_;
};

}  // namespace langrig
