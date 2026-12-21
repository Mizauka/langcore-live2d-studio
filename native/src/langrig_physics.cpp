#include "langrig_physics.hpp"

#include <algorithm>
#include <cmath>

namespace langrig {

namespace {
constexpr float kDriveLowpassTau = 0.025f;
}

PhysicsEngine::PhysicsEngine() {
  ConfigureFromSpec({});
}

void PhysicsEngine::ConfigureFromSpec(const PhysicsSpec& spec) {
  const auto& lim = spec.softLimits;
  auto cfgChain = [&](MultiPendulumChain& chain,
                      const char* name,
                      const std::vector<PendulumNodeConfig>& fallbackNodes,
                      const PendulumAsymmetry& fallbackAsym = {}) {
    auto it = spec.chains.find(name);
    if (it != spec.chains.end() && !it->second.nodes.empty()) {
      chain.Configure(it->second.nodes, it->second.asymmetry.enabled ? it->second.asymmetry : fallbackAsym, lim);
    } else {
      chain.Configure(fallbackNodes, fallbackAsym, lim);
    }
  };

  cfgChain(hairFrontChain_, "hairFront",
           {{0.8f, 0.95f, 6.4f, 52.0f, 1.0f}});
  cfgChain(hairSideChain_, "hairSide",
           {{0.95f, 1.0f, 5.5f, 46.0f, 0.85f}, {1.25f, 1.15f, 4.4f, 36.0f, 1.15f}});
  cfgChain(hairSideLChain_, "hairSideL",
           {{0.95f, 1.0f, 5.5f, 46.0f, 0.85f}, {1.25f, 1.15f, 4.4f, 36.0f, 1.15f}},
           {true, 1.0f, 0.16f, 0.14f, 0.45f});
  cfgChain(hairSideRChain_, "hairSideR",
           {{0.95f, 1.0f, 5.5f, 46.0f, 0.85f}, {1.25f, 1.15f, 4.4f, 36.0f, 1.15f}},
           {true, -1.0f, 0.16f, 0.14f, 0.45f});
  cfgChain(hairBackChain_, "hairBack",
           {{1.15f, 0.92f, 5.0f, 38.0f, 0.85f}, {1.45f, 1.1f, 4.0f, 30.0f, 1.15f}});
  cfgChain(ahogeChain_, "ahoge",
           {{0.65f, 1.45f, 3.6f, 68.0f, 1.15f}});
  cfgChain(catEarChain_, "catEar",
           {{0.6f, 1.25f, 5.4f, 88.0f, 1.0f}});
  cfgChain(eyeJellyXChain_, "eyeJellyX",
           {{0.55f, 1.35f, 4.2f, 95.0f, 1.0f}});
  cfgChain(eyeJellyYChain_, "eyeJellyY",
           {{0.55f, 1.45f, 4.0f, 98.0f, 1.0f}});
  cfgChain(lashWiggleChain_, "lashWiggle",
           {{0.45f, 1.5f, 5.8f, 120.0f, 1.0f}});
  cfgChain(skirtChain_, "skirt",
           {{1.45f, 0.95f, 4.3f, 32.0f, 1.05f}});
  cfgChain(ribbonChain_, "ribbon",
           {{1.1f, 1.15f, 3.8f, 34.0f, 0.85f}, {1.4f, 1.35f, 3.1f, 26.0f, 1.2f}});
  cfgChain(tailChain_, "tail",
           {{1.05f, 0.9f, 3.4f, 28.0f, 0.85f},
            {1.35f, 1.15f, 2.8f, 22.0f, 1.05f},
            {1.65f, 1.35f, 2.3f, 17.0f, 1.2f}});
}

void PhysicsEngine::Reset() {
  hairFrontChain_.Reset();
  hairSideChain_.Reset();
  hairSideLChain_.Reset();
  hairSideRChain_.Reset();
  hairBackChain_.Reset();
  ahogeChain_.Reset();
  catEarChain_.Reset();
  eyeJellyXChain_.Reset();
  eyeJellyYChain_.Reset();
  lashWiggleChain_.Reset();
  skirtChain_.Reset();
  ribbonChain_.Reset();
  tailChain_.Reset();
  bustX_ = bustVX_ = bustY_ = bustVY_ = 0.0f;
  earTwitchL_ = earTwitchVL_ = earTwitchTimerL_ = earTwitchAmpL_ = 0.0f;
  earTwitchR_ = earTwitchVR_ = earTwitchTimerR_ = earTwitchAmpR_ = 0.0f;
  tailWagPhase_ = tailWagBurstRemaining_ = tailWagBurstPhase_ = tailWagBurstAmp_ = 0.0f;
  smoothVx_ = smoothVy_ = smoothVz_ = smoothVbx_ = smoothVbz_ = 0.0f;
  vpxLp_ = vpyLp_ = vpzLp_ = bustFxLp_ = bustFyLp_ = 0.0f;
  prevInitialized_ = false;
  physAccumDt_ = 0.0f;
  hasCachedPhysOut_ = false;
  blinkPhase_ = -1.0f;
  blinkTimer_ = 2.2f;
}

void PhysicsEngine::TriggerEarTwitch(const std::string& side, float strength) {
  const float amp = std::isfinite(strength) ? ClampF(strength, 0.25f, 1.5f) : 1.0f;
  if (side == "L" || side == "both" || side == "left") {
    earTwitchTimerL_ = 0.0001f;
    earTwitchAmpL_ = amp;
  }
  if (side == "R" || side == "both" || side == "right") {
    earTwitchTimerR_ = 0.0001f;
    earTwitchAmpR_ = amp;
  }
}

void PhysicsEngine::TriggerTailWag(float strength) {
  const float amp = std::isfinite(strength) ? ClampF(strength, 0.3f, 1.5f) : 1.0f;
  tailWagBurstRemaining_ = 0.95f;
  tailWagBurstPhase_ = 0.0f;
  tailWagBurstAmp_ = amp;
}

void PhysicsEngine::StepEarTwitch(float dt, float& angle, float& vel, float& timer, float amp) {
  float drive = 0.0f;
  if (timer > 0.0f) {
    if (timer < 0.065f) drive = 220.0f * amp;
    else if (timer < 0.135f) drive = -175.0f * amp;
    else if (timer < 0.195f) drive = 115.0f * amp;
    timer += dt;
    if (timer >= 0.22f) timer = 0.0f;
  }
  if (timer == 0.0f && std::fabs(angle) < 1e-4f && std::fabs(vel) < 1e-4f) {
    angle = 0.0f;
    vel = 0.0f;
    return;
  }
  constexpr float earKnee = 1.5f;
  const float earOver = angle > earKnee ? (angle - earKnee) : (angle < -earKnee ? (angle + earKnee) : 0.0f);
  float limitForce = 0.0f;
  float damp = 8.8f;
  if (earOver != 0.0f) {
    const float u = std::min(1.0f, std::fabs(earOver) / 0.7f);
    const float effK = 165.0f * 4.5f * u;
    limitForce = -earOver * effK;
    const float crit = 2.0f * std::sqrt(165.0f + effK);
    damp = std::max(damp, crit - std::max(0.0f, 2.0f * std::sqrt(165.0f) - damp) * (1.0f - u));
  }
  const float accel = -165.0f * angle + drive + limitForce;
  vel = (vel + accel * dt) * std::exp(-damp * dt);
  angle = ClampF(angle + vel * dt, -2.6f, 2.6f);
}

void PhysicsEngine::StepBust(
    float dt,
    ParamValues& out,
    const PhysicsConfig& config,
    float vx,
    float vy,
    float vbx,
    float vbz,
    float vpx,
    float vpy,
    float vpz) {
  const float intensity = std::isfinite(config.bustIntensity) ? std::max(0.0f, config.bustIntensity) : 1.0f;
  if (intensity <= 0.0001f) {
    bustX_ = bustVX_ = bustY_ = bustVY_ = 0.0f;
    out[ParamId::ParamBustX] = 0.0f;
    out[ParamId::ParamBustY] = 0.0f;
    return;
  }
  const float soft = std::isfinite(config.bustSoftness) ? ClampF(config.bustSoftness, 0.4f, 2.0f) : 1.0f;
  const float vby = (out[ParamId::ParamBodyAngleY] - prevBodyY_) / dt;
  const float vBreath = (out[ParamId::ParamBreath] - prevBreath_) / dt;

  const float kY = 150.0f / (soft * soft);
  const float kX = 118.0f / (soft * soft);
  const float c = 5.2f / soft;

  float fy = vby * 2.7f + vBreath * 13.0f + vy * 0.3f + vpy * 18.0f + vpz * 11.0f;
  float fx = -vbx * 1.45f - vbz * 1.8f - vx * 0.25f - vpx * 16.0f;
  const float lp = 1.0f - std::exp(-dt / kDriveLowpassTau);
  bustFyLp_ += (fy - bustFyLp_) * lp;
  bustFxLp_ += (fx - bustFxLp_) * lp;
  fy = SoftClamp(bustFyLp_, kY * 1.4f, 0.7f);
  fx = SoftClamp(bustFxLp_, kX * 1.4f, 0.7f);

  const float targetX = (out[ParamId::ParamBodyAngleZ] / 12.0f) * 0.22f;
  const float targetY = 0.0f;

  const int steps = std::max(2, static_cast<int>(std::ceil(dt / (1.0f / 240.0f))));
  const float h = dt / static_cast<float>(steps);
  constexpr float bustBrakeStart = 0.80f;
  constexpr float bustBrakeEnd = 1.55f;
  constexpr float bustSpringKnee = 1.05f;
  constexpr float bustSpringCushion = 0.55f;

  for (int i = 0; i < steps; ++i) {
    float limitFy = 0.0f;
    float dampY = c;
    const float absY = std::fabs(bustY_);
    if (absY > bustBrakeStart) {
      const float signY = bustY_ >= 0.0f ? 1.0f : -1.0f;
      const float p = Clamp01((absY - bustBrakeStart) / (bustBrakeEnd - bustBrakeStart));
      const float sp = p * p * (3.0f - 2.0f * p);
      const float dirW = 0.5f + 0.5f * std::tanh((bustVY_ * signY) / 1.2f);
      dampY = std::max(dampY, c + (2.2f * std::sqrt(kY) - c) * sp * dirW);
    }
    const float overY = bustY_ > bustSpringKnee ? (bustY_ - bustSpringKnee)
                        : (bustY_ < -bustSpringKnee ? (bustY_ + bustSpringKnee) : 0.0f);
    if (overY != 0.0f) {
      const float u = std::min(1.0f, std::fabs(overY) / bustSpringCushion);
      const float effK = kY * 6.0f * u;
      limitFy = -overY * effK;
      const float crit = 2.0f * std::sqrt(kY + effK);
      dampY = std::max(dampY, crit - std::max(0.0f, 2.0f * std::sqrt(kY) - c) * (1.0f - u));
    }
    bustVY_ += (fy + (targetY - bustY_) * kY + limitFy) * h;
    bustVY_ *= std::exp(-dampY * h);
    bustY_ += bustVY_ * h;

    float limitFx = 0.0f;
    float dampX = c;
    const float absX = std::fabs(bustX_);
    if (absX > bustBrakeStart) {
      const float signX = bustX_ >= 0.0f ? 1.0f : -1.0f;
      const float p = Clamp01((absX - bustBrakeStart) / (bustBrakeEnd - bustBrakeStart));
      const float sp = p * p * (3.0f - 2.0f * p);
      const float dirW = 0.5f + 0.5f * std::tanh((bustVX_ * signX) / 1.2f);
      dampX = std::max(dampX, c + (2.2f * std::sqrt(kX) - c) * sp * dirW);
    }
    const float overX = bustX_ > bustSpringKnee ? (bustX_ - bustSpringKnee)
                        : (bustX_ < -bustSpringKnee ? (bustX_ + bustSpringKnee) : 0.0f);
    if (overX != 0.0f) {
      const float u = std::min(1.0f, std::fabs(overX) / bustSpringCushion);
      const float effK = kX * 6.0f * u;
      limitFx = -overX * effK;
      const float crit = 2.0f * std::sqrt(kX + effK);
      dampX = std::max(dampX, crit - std::max(0.0f, 2.0f * std::sqrt(kX) - c) * (1.0f - u));
    }
    bustVX_ += (fx + (targetX - bustX_) * kX + limitFx) * h;
    bustVX_ *= std::exp(-dampX * h);
    bustX_ += bustVX_ * h;
  }

  bustY_ = ClampF(bustY_, -2.4f, 2.4f);
  bustX_ = ClampF(bustX_, -2.4f, 2.4f);
  const float yArc = bustY_ - 0.12f * bustX_ * bustX_;
  out[ParamId::ParamBustX] = std::tanh(bustX_ * intensity);
  out[ParamId::ParamBustY] = std::tanh(yArc * intensity);
}

void PhysicsEngine::Update(
    float dtRaw,
    const ParamValues& input,
    const PhysicsConfig& config,
    bool allowAutoBlink,
    ParamValues& out,
    float dragVelX,
    float dragVelY,
    float dragVelZ,
    float dragAccX,
    float dragAccY) {
  // ZERO positive floor on dt! In Unlimited FPS mode with Zero-Submit Skip, iterations can take
  // 2-10 microseconds; flooring dt to 1e-5f artificially multiplied wall-clock elapsed_ by 3-5x!
  const float dt = ClampF(dtRaw, 0.0f, 0.05f);
  elapsed_ += static_cast<double>(dt);
  const float tSec = static_cast<float>(elapsed_);
  out = input;

  if (config.breathEnabled) {
    const float wave = 0.5f + 0.5f * std::sin(tSec * 1.82f * config.breathSpeed);
    out[ParamId::ParamBreath] = Clamp01(wave * std::min(1.4f, config.breathAmp));
  }

  if (config.ledPulse && out[ParamId::ParamCatEarGlow] > 0.01f) {
    const float pulse = 0.16f * std::sin(tSec * 2.4f) + 0.06f * std::sin(tSec * 5.3f);
    out[ParamId::ParamCatEarGlow] = ClampF(out[ParamId::ParamCatEarGlow] + pulse, 0.05f, 1.5f);
  }

  if (config.autoBlink && allowAutoBlink) {
    std::uniform_real_distribution<float> u01(0.0f, 1.0f);
    if (blinkPhase_ < 0.0f) {
      blinkTimer_ -= dt;
      if (blinkTimer_ <= 0.0f) {
        blinkPhase_ = 0.0f;
        const bool isDouble = u01(rng_) < 0.16f;
        const float jitter = 0.65f + u01(rng_) * 0.7f;
        blinkTimer_ = isDouble ? 0.28f : std::max(1.2f, config.blinkInterval * jitter);
      }
    } else {
      constexpr float blinkDuration = 0.19f;
      blinkPhase_ += dt / blinkDuration;
      if (blinkPhase_ >= 1.0f) {
        blinkPhase_ = -1.0f;
      } else {
        const float p = blinkPhase_;
        const float closedAmount =
            p < 0.36f ? std::sin((p / 0.36f) * (kPi * 0.5f))
                      : std::cos(((p - 0.36f) / 0.64f) * (kPi * 0.5f));
        const float mult = std::max(0.0f, 1.0f - closedAmount);
        out[ParamId::ParamEyeLOpen] *= mult;
        out[ParamId::ParamEyeROpen] *= mult;
      }
    }
  }

  // Integrate spring-pendulum chains & velocity derivatives at <= 240 Hz (stepDt >= 4.17ms) so
  // uncapped multi-thousand FPS never loses float derivative precision or over-steps StepBust!
  physAccumDt_ += dt;
  constexpr float kMinPhysStepSec = 1.0f / 240.0f;
  if (config.enabled && prevInitialized_ && hasCachedPhysOut_ && physAccumDt_ < kMinPhysStepSec) {
    constexpr ParamId kPhysOutIds[] = {
        ParamId::ParamHairFront, ParamId::ParamHairSide1, ParamId::ParamHairSide2,
        ParamId::ParamHairSideL1, ParamId::ParamHairSideL2, ParamId::ParamHairSideR1, ParamId::ParamHairSideR2,
        ParamId::ParamHairBack1, ParamId::ParamHairBack2, ParamId::ParamAhoge, ParamId::ParamCatEarBounce,
        ParamId::ParamEarTwitchL, ParamId::ParamEarTwitchR, ParamId::ParamEyeJellyX, ParamId::ParamEyeJellyY,
        ParamId::ParamLashWiggle, ParamId::ParamSkirtSway, ParamId::ParamRibbonSway, ParamId::ParamTailSway,
        ParamId::ParamBustX, ParamId::ParamBustY,
    };
    for (ParamId id : kPhysOutIds) {
      out[id] = cachedPhysOut_[id];
    }
    return;
  }

  const float stepDt = prevInitialized_ ? std::min(0.05f, physAccumDt_) : std::max(dt, kMinPhysStepSec);
  physAccumDt_ = 0.0f;

  float stage[4] = {};
  if (config.enabled) {
    const float avgEyeOpen = (out[ParamId::ParamEyeLOpen] + out[ParamId::ParamEyeROpen]) * 0.5f;
    const float curPosX = std::isfinite(out[ParamId::ParamBodyPosX]) ? out[ParamId::ParamBodyPosX] : 0.0f;
    const float curPosY = std::isfinite(out[ParamId::ParamBodyPosY]) ? out[ParamId::ParamBodyPosY] : 0.0f;
    const float curPosZ = std::isfinite(out[ParamId::ParamBodyPosZ]) ? out[ParamId::ParamBodyPosZ] : 0.0f;
    if (!prevInitialized_) {
      prevAngleX_ = out[ParamId::ParamAngleX];
      prevAngleY_ = out[ParamId::ParamAngleY];
      prevAngleZ_ = out[ParamId::ParamAngleZ];
      prevBodyX_ = out[ParamId::ParamBodyAngleX];
      prevBodyZ_ = out[ParamId::ParamBodyAngleZ];
      prevBodyY_ = out[ParamId::ParamBodyAngleY];
      prevPosX_ = curPosX;
      prevPosY_ = curPosY;
      prevPosZ_ = curPosZ;
      prevBreath_ = out[ParamId::ParamBreath];
      prevGazeX_ = out[ParamId::ParamEyeBallX];
      prevGazeY_ = out[ParamId::ParamEyeBallY];
      prevEyeOpen_ = avgEyeOpen;
      prevInitialized_ = true;
      smoothVx_ = smoothVy_ = smoothVz_ = smoothVbx_ = smoothVbz_ = 0.0f;
      vpxLp_ = vpyLp_ = vpzLp_ = bustFxLp_ = bustFyLp_ = 0.0f;
    }

    const float lp = 1.0f - std::exp(-stepDt / kDriveLowpassTau);
    smoothVx_ += ((out[ParamId::ParamAngleX] - prevAngleX_) / stepDt - smoothVx_) * lp;
    smoothVy_ += ((out[ParamId::ParamAngleY] - prevAngleY_) / stepDt - smoothVy_) * lp;
    smoothVz_ += ((out[ParamId::ParamAngleZ] - prevAngleZ_) / stepDt - smoothVz_) * lp;
    smoothVbx_ += ((out[ParamId::ParamBodyAngleX] - prevBodyX_) / stepDt - smoothVbx_) * lp;
    smoothVbz_ += ((out[ParamId::ParamBodyAngleZ] - prevBodyZ_) / stepDt - smoothVbz_) * lp;
    vpxLp_ += ((curPosX - prevPosX_) / stepDt - vpxLp_) * lp;
    vpyLp_ += ((curPosY - prevPosY_) / stepDt - vpyLp_) * lp;
    vpzLp_ += ((curPosZ - prevPosZ_) / stepDt - vpzLp_) * lp;

    const float vx = smoothVx_;
    const float vy = smoothVy_;
    const float vz = smoothVz_;
    const float vbx = smoothVbx_;
    const float vbz = smoothVbz_;
    const float dragS = ClampF(config.dragPhysicsStrength, 0.0f, 2.5f);
    const float vpx = SoftClamp(vpxLp_ + (dragVelX * 1.65f + dragAccX * 0.095f) * dragS, 10.0f, 0.72f);
    const float vpy = SoftClamp(vpyLp_ + (dragVelY * 1.50f + dragAccY * 0.085f) * dragS, 10.0f, 0.72f);
    const float vpz = SoftClamp(vpzLp_ + dragVelZ * 1.15f * dragS, 8.0f, 0.68f);
    const float dragTrailX = SoftClamp(-dragVelX * 0.28f * dragS, 0.58f, 0.72f);
    const float vgx = (out[ParamId::ParamEyeBallX] - prevGazeX_) / stepDt;
    const float vgy = (out[ParamId::ParamEyeBallY] - prevGazeY_) / stepDt;
    const float vEyeOpen = (avgEyeOpen - prevEyeOpen_) / stepDt;

    const float kMult = config.hairStiffness;
    const float dMult = config.hairDamping;
    const float clothMult = config.clothIntensity;
    const float jellyMult = config.eyeJellyIntensity;

    const float breeze1 = std::sin(tSec * 1.45f) * 0.042f + std::sin(tSec * 2.7f) * 0.014f;
    const float breeze2 = std::sin(tSec * 1.2f + 0.8f) * 0.05f;

    const float headGravityTilt =
        (out[ParamId::ParamAngleZ] / 30.0f) * 0.72f + (out[ParamId::ParamBodyAngleZ] / 15.0f) * 0.35f;
    const float hairImpulse = (-vx * 0.015f - vz * 0.022f - vbz * 0.028f) * 14.0f - vpx * 7.5f;

    hairFrontChain_.StepInto(stepDt, headGravityTilt * 0.68f + breeze1 * 0.75f + dragTrailX * 0.75f, hairImpulse * 0.85f, kMult, dMult, stage);
    out[ParamId::ParamHairFront] = stage[0];

    hairSideChain_.StepInto(stepDt, headGravityTilt + breeze1 + dragTrailX, hairImpulse * 1.15f, kMult, dMult, stage);
    out[ParamId::ParamHairSide1] = stage[0];
    out[ParamId::ParamHairSide2] = stage[1];

    const float sideGravityL = headGravityTilt < 0.0f ? headGravityTilt * 0.2f : headGravityTilt;
    hairSideLChain_.StepInto(stepDt, sideGravityL + breeze1 + dragTrailX * 0.95f, hairImpulse * 1.15f, kMult, dMult, stage);
    out[ParamId::ParamHairSideL1] = stage[0];
    out[ParamId::ParamHairSideL2] = stage[1];

    const float sideGravityR = headGravityTilt > 0.0f ? headGravityTilt * 0.2f : headGravityTilt;
    hairSideRChain_.StepInto(stepDt, sideGravityR + breeze1 + dragTrailX * 0.95f, hairImpulse * 1.15f, kMult, dMult, stage);
    out[ParamId::ParamHairSideR1] = stage[0];
    out[ParamId::ParamHairSideR2] = stage[1];

    hairBackChain_.StepInto(
        stepDt, headGravityTilt * 0.92f - (out[ParamId::ParamAngleX] / 30.0f) * 0.25f + breeze2 + dragTrailX * 1.10f,
        hairImpulse * 0.95f, kMult, dMult, stage);
    out[ParamId::ParamHairBack1] = stage[0];
    out[ParamId::ParamHairBack2] = stage[1];

    const float happyPerk =
        ((out[ParamId::ParamEyeLSmile] + out[ParamId::ParamEyeRSmile]) * 0.5f) * 0.2f +
        out[ParamId::ParamEyeStarry] * 0.28f;
    const float ahogeImpulse = (-vx * 0.021f - vz * 0.032f + vy * 0.02f) * 16.0f -
                               vpx * 8.5f + vpy * 6.0f + vpz * 3.0f;
    ahogeChain_.StepInto(stepDt, headGravityTilt * 0.85f + breeze1 * 1.6f + happyPerk + dragTrailX * 1.05f, ahogeImpulse, kMult, dMult, stage);
    out[ParamId::ParamAhoge] = stage[0];

    const float earImpulse =
        ((-vy * 0.036f + std::fabs(vz) * 0.014f) * 20.0f + vpy * 7.5f + vpz * 3.8f) * config.earBounce;
    const float earTarget = (out[ParamId::ParamBreath] - 0.5f) * 0.14f * config.earBounce;
    catEarChain_.StepInto(stepDt, earTarget, earImpulse, kMult, dMult, stage);
    out[ParamId::ParamCatEarBounce] = stage[0];

    const float jellyImpulseX = ((-vgx * 0.95f - vx * 0.016f - vz * 0.018f) * 18.0f - vpx * 5.0f) * jellyMult;
    const float jellyImpulseY =
        ((-vgy * 0.95f + vy * 0.018f + vEyeOpen * 0.55f) * 18.0f + vpy * 4.5f + vpz * 2.2f) * jellyMult;
    eyeJellyXChain_.StepInto(stepDt, 0.0f, jellyImpulseX, 1.0f, 0.85f, stage);
    out[ParamId::ParamEyeJellyX] = stage[0];
    eyeJellyYChain_.StepInto(stepDt, 0.0f, jellyImpulseY, 1.0f, 0.85f, stage);
    out[ParamId::ParamEyeJellyY] = stage[0];

    const float lashImpulse = (vEyeOpen * 0.72f - vz * 0.018f) * 16.0f * jellyMult;
    lashWiggleChain_.StepInto(stepDt, 0.0f, lashImpulse, 1.0f, 1.0f, stage);
    out[ParamId::ParamLashWiggle] = stage[0];

    const float bodyGravityTilt =
        (out[ParamId::ParamBodyAngleZ] / 12.0f) * 0.52f + (-out[ParamId::ParamBodyAngleX] / 15.0f) * 0.25f +
        dragTrailX * 0.95f;
    const float clothImpulse = ((-vbx * 0.042f - vbz * 0.055f - vx * 0.008f) * 18.0f - vpx * 9.5f) * clothMult;
    skirtChain_.StepInto(stepDt, (bodyGravityTilt + breeze2 * 0.65f) * clothMult, clothImpulse, kMult * 0.9f, dMult, stage);
    out[ParamId::ParamSkirtSway] = stage[0];

    ribbonChain_.StepInto(
        stepDt, (bodyGravityTilt * 1.15f + breeze1 * 1.25f) * clothMult, clothImpulse * 1.32f,
        kMult * 0.85f, dMult * 0.92f, stage);
    out[ParamId::ParamRibbonSway] = stage[1];

    StepEarTwitch(stepDt, earTwitchL_, earTwitchVL_, earTwitchTimerL_, earTwitchAmpL_);
    out[ParamId::ParamEarTwitchL] = earTwitchL_ == 0.0f ? 0.0f : 1.2f * std::tanh(earTwitchL_ / 1.2f);
    StepEarTwitch(stepDt, earTwitchR_, earTwitchVR_, earTwitchTimerR_, earTwitchAmpR_);
    out[ParamId::ParamEarTwitchR] = earTwitchR_ == 0.0f ? 0.0f : 1.2f * std::tanh(earTwitchR_ / 1.2f);

    const float tailWave =
        std::sin(tSec * 1.35f) * 0.14f +
        std::sin(tSec * 0.68f + 1.1f) * 0.06f +
        (out[ParamId::ParamBreath] - 0.5f) * 0.12f;
    const float manualWag = Clamp01(out[ParamId::ParamTailWag]);
    float manualWagTarget = 0.0f;
    float manualWagImpulse = 0.0f;
    if (manualWag > 0.002f) {
      tailWagPhase_ += stepDt * (2.4f + manualWag * 2.4f);
      manualWagTarget =
          (std::sin(tailWagPhase_) + 0.14f * std::sin(2.0f * tailWagPhase_ + 0.45f)) * manualWag * 0.95f;
      manualWagImpulse = std::cos(tailWagPhase_) * manualWag * 12.0f;
    }
    float burstEnv = 0.0f;
    float burstTarget = 0.0f;
    float burstImpulse = 0.0f;
    if (tailWagBurstRemaining_ > 0.0f) {
      burstEnv = std::sin((tailWagBurstRemaining_ / 0.95f) * kPi);
      tailWagBurstPhase_ += stepDt * 7.0f;
      burstTarget = std::sin(tailWagBurstPhase_) * burstEnv * tailWagBurstAmp_ * 1.15f;
      burstImpulse = std::cos(tailWagBurstPhase_) * burstEnv * tailWagBurstAmp_ * 11.0f;
      tailWagBurstRemaining_ = std::max(0.0f, tailWagBurstRemaining_ - stepDt);
    }
    const float activeWag = std::min(1.0f, std::max(manualWag, burstEnv * tailWagBurstAmp_));
    const float tailGravityTarget =
        ((out[ParamId::ParamBodyAngleZ] / 12.0f) * 0.48f + (-out[ParamId::ParamBodyAngleX] / 15.0f) * 0.25f +
         dragTrailX * 1.05f) * clothMult +
        tailWave * (0.65f + 0.35f * clothMult) + manualWagTarget + burstTarget;
    const float tailImpulse =
        ((-vbx * 0.048f - vbz * 0.052f) * 16.0f - vpx * 8.5f) * clothMult + manualWagImpulse + burstImpulse;
    tailChain_.StepInto(
        stepDt, tailGravityTarget, tailImpulse,
        kMult * (0.78f + activeWag * 0.72f),
        dMult * (0.82f - activeWag * 0.14f),
        stage);
    out[ParamId::ParamTailSway] = stage[2];

    StepBust(stepDt, out, config, vx, vy, vbx, vbz, vpx, vpy, vpz);
    cachedPhysOut_ = out;
    hasCachedPhysOut_ = true;
  } else {
    hasCachedPhysOut_ = false;
    bustX_ = bustVX_ = bustY_ = bustVY_ = 0.0f;
    earTwitchL_ = earTwitchVL_ = earTwitchTimerL_ = 0.0f;
    earTwitchR_ = earTwitchVR_ = earTwitchTimerR_ = 0.0f;
    tailWagBurstRemaining_ = 0.0f;
    smoothVx_ = smoothVy_ = smoothVz_ = smoothVbx_ = smoothVbz_ = 0.0f;
    vpxLp_ = vpyLp_ = vpzLp_ = bustFxLp_ = bustFyLp_ = 0.0f;
    out[ParamId::ParamEarTwitchL] = 0.0f;
    out[ParamId::ParamEarTwitchR] = 0.0f;
    out[ParamId::ParamHairSideL1] = 0.0f;
    out[ParamId::ParamHairSideL2] = 0.0f;
    out[ParamId::ParamHairSideR1] = 0.0f;
    out[ParamId::ParamHairSideR2] = 0.0f;
    out[ParamId::ParamBustX] = 0.0f;
    out[ParamId::ParamBustY] = 0.0f;
  }

  prevAngleX_ = out[ParamId::ParamAngleX];
  prevAngleY_ = out[ParamId::ParamAngleY];
  prevAngleZ_ = out[ParamId::ParamAngleZ];
  prevBodyX_ = out[ParamId::ParamBodyAngleX];
  prevBodyZ_ = out[ParamId::ParamBodyAngleZ];
  prevBodyY_ = out[ParamId::ParamBodyAngleY];
  prevPosX_ = std::isfinite(out[ParamId::ParamBodyPosX]) ? out[ParamId::ParamBodyPosX] : 0.0f;
  prevPosY_ = std::isfinite(out[ParamId::ParamBodyPosY]) ? out[ParamId::ParamBodyPosY] : 0.0f;
  prevPosZ_ = std::isfinite(out[ParamId::ParamBodyPosZ]) ? out[ParamId::ParamBodyPosZ] : 0.0f;
  prevBreath_ = out[ParamId::ParamBreath];
  prevGazeX_ = out[ParamId::ParamEyeBallX];
  prevGazeY_ = out[ParamId::ParamEyeBallY];
  prevEyeOpen_ = (out[ParamId::ParamEyeLOpen] + out[ParamId::ParamEyeROpen]) * 0.5f;
}

}  // namespace langrig
