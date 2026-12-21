#pragma once

#include "langrig_math.hpp"
#include "langrig_types.hpp"

#include <random>

namespace langrig {

class PhysicsEngine {
 public:
  PhysicsEngine();

  void ConfigureFromSpec(const PhysicsSpec& spec);
  void Reset();

  void TriggerEarTwitch(const std::string& side, float strength = 1.0f);
  void TriggerTailWag(float strength = 1.0f);

  void Update(
      float dtRaw,
      const ParamValues& input,
      const PhysicsConfig& config,
      bool allowAutoBlink,
      ParamValues& out,
      float dragVelX = 0.0f,
      float dragVelY = 0.0f,
      float dragVelZ = 0.0f,
      float dragAccX = 0.0f,
      float dragAccY = 0.0f);

 private:
  void StepEarTwitch(
      float dt,
      float& angle,
      float& vel,
      float& timer,
      float amp);
  void StepBust(
      float dt,
      ParamValues& out,
      const PhysicsConfig& config,
      float vx,
      float vy,
      float vbx,
      float vbz,
      float vpx,
      float vpy,
      float vpz);

  MultiPendulumChain hairFrontChain_;
  MultiPendulumChain hairSideChain_;
  MultiPendulumChain hairSideLChain_;
  MultiPendulumChain hairSideRChain_;
  MultiPendulumChain hairBackChain_;
  MultiPendulumChain ahogeChain_;
  MultiPendulumChain catEarChain_;
  MultiPendulumChain eyeJellyXChain_;
  MultiPendulumChain eyeJellyYChain_;
  MultiPendulumChain lashWiggleChain_;
  MultiPendulumChain skirtChain_;
  MultiPendulumChain ribbonChain_;
  MultiPendulumChain tailChain_;

  float bustX_ = 0.0f;
  float bustVX_ = 0.0f;
  float bustY_ = 0.0f;
  float bustVY_ = 0.0f;
  float prevBodyY_ = 0.0f;
  float prevBreath_ = 0.5f;

  float earTwitchL_ = 0.0f;
  float earTwitchVL_ = 0.0f;
  float earTwitchTimerL_ = 0.0f;
  float earTwitchAmpL_ = 0.0f;
  float earTwitchR_ = 0.0f;
  float earTwitchVR_ = 0.0f;
  float earTwitchTimerR_ = 0.0f;
  float earTwitchAmpR_ = 0.0f;
  float tailWagPhase_ = 0.0f;
  float tailWagBurstRemaining_ = 0.0f;
  float tailWagBurstPhase_ = 0.0f;
  float tailWagBurstAmp_ = 0.0f;

  float prevAngleX_ = 0.0f;
  float prevAngleY_ = 0.0f;
  float prevAngleZ_ = 0.0f;
  float prevBodyX_ = 0.0f;
  float prevBodyZ_ = 0.0f;
  float prevPosX_ = 0.0f;
  float prevPosY_ = 0.0f;
  float prevPosZ_ = 0.0f;
  float prevGazeX_ = 0.0f;
  float prevGazeY_ = 0.0f;
  float prevEyeOpen_ = 1.0f;
  bool prevInitialized_ = false;

  float smoothVx_ = 0.0f;
  float smoothVy_ = 0.0f;
  float smoothVz_ = 0.0f;
  float smoothVbx_ = 0.0f;
  float smoothVbz_ = 0.0f;
  float vpxLp_ = 0.0f;
  float vpyLp_ = 0.0f;
  float vpzLp_ = 0.0f;
  float bustFxLp_ = 0.0f;
  float bustFyLp_ = 0.0f;

  double elapsed_ = 0.0;
  float physAccumDt_ = 0.0f;
  ParamValues cachedPhysOut_{};
  bool hasCachedPhysOut_ = false;
  float blinkTimer_ = 2.4f;
  float blinkPhase_ = -1.0f;
  std::mt19937 rng_{0x51746964u};
};

}  // namespace langrig
