#pragma once

#include <array>
#include <cctype>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace langrig {

// Complete Photoshop / Clip Studio Paint layer blend modes (27 modes).
enum class LayerBlendMode : uint8_t {
  Normal = 0,
  // Darken group
  Darken = 1,
  Multiply = 2,
  ColorBurn = 3,
  LinearBurn = 4,
  DarkerColor = 5,
  // Lighten & Glow group
  Lighten = 6,
  Screen = 7,
  ColorDodge = 8,
  LinearDodge = 9,   // Photoshop Linear Dodge (Add)
  LighterColor = 10,
  Glow = 11,         // CSP/SAI Add (Glow) luminous highlight boost
  // Contrast group
  Overlay = 12,
  SoftLight = 13,
  HardLight = 14,
  VividLight = 15,
  LinearLight = 16,
  PinLight = 17,
  HardMix = 18,
  // Inversion / Cancellation group
  Difference = 19,
  Exclusion = 20,
  Subtract = 21,
  Divide = 22,
  // Component (HSL / HSY) group
  Hue = 23,
  Saturation = 24,
  Color = 25,
  Luminosity = 26,
};

inline const char* LayerBlendModeToString(LayerBlendMode mode) {
  switch (mode) {
    case LayerBlendMode::Normal: return "normal";
    case LayerBlendMode::Darken: return "darken";
    case LayerBlendMode::Multiply: return "multiply";
    case LayerBlendMode::ColorBurn: return "color_burn";
    case LayerBlendMode::LinearBurn: return "linear_burn";
    case LayerBlendMode::DarkerColor: return "darker_color";
    case LayerBlendMode::Lighten: return "lighten";
    case LayerBlendMode::Screen: return "screen";
    case LayerBlendMode::ColorDodge: return "color_dodge";
    case LayerBlendMode::LinearDodge: return "linear_dodge";
    case LayerBlendMode::LighterColor: return "lighter_color";
    case LayerBlendMode::Glow: return "glow";
    case LayerBlendMode::Overlay: return "overlay";
    case LayerBlendMode::SoftLight: return "soft_light";
    case LayerBlendMode::HardLight: return "hard_light";
    case LayerBlendMode::VividLight: return "vivid_light";
    case LayerBlendMode::LinearLight: return "linear_light";
    case LayerBlendMode::PinLight: return "pin_light";
    case LayerBlendMode::HardMix: return "hard_mix";
    case LayerBlendMode::Difference: return "difference";
    case LayerBlendMode::Exclusion: return "exclusion";
    case LayerBlendMode::Subtract: return "subtract";
    case LayerBlendMode::Divide: return "divide";
    case LayerBlendMode::Hue: return "hue";
    case LayerBlendMode::Saturation: return "saturation";
    case LayerBlendMode::Color: return "color";
    case LayerBlendMode::Luminosity: return "luminosity";
  }
  return "normal";
}

inline LayerBlendMode LayerBlendModeFromPsdKey(std::string_view key4) {
  if (key4 == "dark") return LayerBlendMode::Darken;
  if (key4 == "mul ") return LayerBlendMode::Multiply;
  if (key4 == "idiv") return LayerBlendMode::ColorBurn;
  if (key4 == "lbrn") return LayerBlendMode::LinearBurn;
  if (key4 == "dkCl") return LayerBlendMode::DarkerColor;
  if (key4 == "lite") return LayerBlendMode::Lighten;
  if (key4 == "scrn") return LayerBlendMode::Screen;
  if (key4 == "div ") return LayerBlendMode::ColorDodge;
  if (key4 == "lddg") return LayerBlendMode::LinearDodge;
  if (key4 == "lgCl") return LayerBlendMode::LighterColor;
  if (key4 == "over") return LayerBlendMode::Overlay;
  if (key4 == "sLit") return LayerBlendMode::SoftLight;
  if (key4 == "hLit") return LayerBlendMode::HardLight;
  if (key4 == "vLit") return LayerBlendMode::VividLight;
  if (key4 == "lLit") return LayerBlendMode::LinearLight;
  if (key4 == "pLit") return LayerBlendMode::PinLight;
  if (key4 == "hMix") return LayerBlendMode::HardMix;
  if (key4 == "diff") return LayerBlendMode::Difference;
  if (key4 == "smud") return LayerBlendMode::Exclusion;
  if (key4 == "fsub") return LayerBlendMode::Subtract;
  if (key4 == "fdiv") return LayerBlendMode::Divide;
  if (key4 == "hue ") return LayerBlendMode::Hue;
  if (key4 == "sat ") return LayerBlendMode::Saturation;
  if (key4 == "colr") return LayerBlendMode::Color;
  if (key4 == "lum ") return LayerBlendMode::Luminosity;
  return LayerBlendMode::Normal;
}

inline std::optional<LayerBlendMode> LayerBlendModeFromString(std::string_view raw) {
  if (raw.size() == 4) {
    const auto psdMode = LayerBlendModeFromPsdKey(raw);
    if (psdMode != LayerBlendMode::Normal || raw == "norm" || raw == "pass") {
      return psdMode;
    }
  }
  std::string norm;
  norm.reserve(raw.size());
  for (unsigned char c : raw) {
    if (c == '-' || c == ' ') norm.push_back('_');
    else norm.push_back(static_cast<char>(std::tolower(c)));
  }
  if (norm == "normal" || norm == "norm" || norm == "pass" || norm == "pass_through") return LayerBlendMode::Normal;
  if (norm == "darken") return LayerBlendMode::Darken;
  if (norm == "multiply" || norm == "mul") return LayerBlendMode::Multiply;
  if (norm == "color_burn" || norm == "colorburn") return LayerBlendMode::ColorBurn;
  if (norm == "linear_burn" || norm == "linearburn") return LayerBlendMode::LinearBurn;
  if (norm == "darker_color" || norm == "darkercolor") return LayerBlendMode::DarkerColor;
  if (norm == "lighten") return LayerBlendMode::Lighten;
  if (norm == "screen") return LayerBlendMode::Screen;
  if (norm == "color_dodge" || norm == "colordodge") return LayerBlendMode::ColorDodge;
  if (norm == "linear_dodge" || norm == "lineardodge" || norm == "add" || norm == "additive") return LayerBlendMode::LinearDodge;
  if (norm == "lighter_color" || norm == "lightercolor") return LayerBlendMode::LighterColor;
  if (norm == "glow" || norm == "add_glow" || norm == "addglow" || norm == "glow_dodge") return LayerBlendMode::Glow;
  if (norm == "overlay") return LayerBlendMode::Overlay;
  if (norm == "soft_light" || norm == "softlight") return LayerBlendMode::SoftLight;
  if (norm == "hard_light" || norm == "hardlight") return LayerBlendMode::HardLight;
  if (norm == "vivid_light" || norm == "vividlight") return LayerBlendMode::VividLight;
  if (norm == "linear_light" || norm == "linearlight") return LayerBlendMode::LinearLight;
  if (norm == "pin_light" || norm == "pinlight") return LayerBlendMode::PinLight;
  if (norm == "hard_mix" || norm == "hardmix") return LayerBlendMode::HardMix;
  if (norm == "difference" || norm == "diff") return LayerBlendMode::Difference;
  if (norm == "exclusion") return LayerBlendMode::Exclusion;
  if (norm == "subtract" || norm == "sub") return LayerBlendMode::Subtract;
  if (norm == "divide" || norm == "div") return LayerBlendMode::Divide;
  if (norm == "hue") return LayerBlendMode::Hue;
  if (norm == "saturation" || norm == "sat") return LayerBlendMode::Saturation;
  if (norm == "color") return LayerBlendMode::Color;
  if (norm == "luminosity" || norm == "lum") return LayerBlendMode::Luminosity;
  return std::nullopt;
}

struct PartPatch {
  std::optional<bool> visible;
  std::optional<float> opacity;
  std::optional<LayerBlendMode> blendMode;
};

enum class PartRole : uint8_t {
  BODY_INNER = 0,
  BODY_GENERIC = 1,
  JACKET_TORSO = 2,
  SKIRT_PLEATED = 3,
  CLOTH_SWAY = 4,
  STRAP = 5,
  HIP_POUCH = 6,
  WAIST_RIBBON = 7,
  RIBBON = 8,
  TAIL = 9,
  ARM_LIMB = 10,
  LOWER_BODY = 11,
  CHEST_ACCESSORY = 12,
  NECK_SHADOW = 13,
  TWINTAIL = 14,
  BUTTERFLY = 15,
  BACK_HAIR_WARP = 16,
  HAIR_BACK_STRAND = 17,
  CAT_EAR = 18,
  HEAD_FIN = 19,
  MAID_HEADDRESS = 20,
  EAR = 21,
  FACE_BASE = 22,
  FACE_EXTRA = 23,
  BLUSH = 24,
  NOSE = 25,
  EYE_SCLERA = 26,
  EYE_IRIS = 27,
  EYE_PUPIL = 28,
  EYE_HIGHLIGHT_MAIN = 29,
  EYE_HIGHLIGHT_SUB = 30,
  EYE_STARRY = 31,
  EYE_LASHES_UPPER = 32,
  EYE_LASHES_LOWER = 33,
  EYE_CREASE = 34,
  EYE_CLOSED = 35,
  EYE_GENERIC = 36,
  BROW = 37,
  MOUTH_CLOSED = 38,
  MOUTH_POUT = 39,
  MOUTH_CAVITY = 40,
  MOUTH_TEETH = 41,
  MOUTH_TONGUE = 42,
  MOUTH_GENERIC = 43,
  HAIR_SIDE = 44,
  HAIR_BANGS = 45,
  AHOGE = 46,
  PROP_HEAD = 47,
  PROP_HAND = 48,
  PROP_FLOAT = 49,
  FALLBACK_HEAD = 50,
  FALLBACK_BODY = 51,
  GLASSES = 52,
  MOUTH_TONGUE_OUT = 53,
  PROP_SHOULDER = 54,
};

enum class ParamId : uint8_t {
  ParamAngleX = 0,
  ParamAngleY,
  ParamAngleZ,
  ParamEyeLOpen,
  ParamEyeROpen,
  ParamEyeLSmile,
  ParamEyeRSmile,
  ParamEyeBallX,
  ParamEyeBallY,
  ParamEyeBallDiffX,
  ParamEyeBallDiffY,
  ParamEyeStarry,
  ParamBrowLY,
  ParamBrowRY,
  ParamBrowLAngle,
  ParamBrowRAngle,
  ParamBrowLForm,
  ParamBrowRForm,
  ParamMouthOpenY,
  ParamMouthForm,
  ParamMouthFunnel,
  ParamMouthPucker,
  ParamMouthX,
  ParamMouthTongueOut,
  ParamMouthPress,
  ParamMouthShrug,
  ParamMouthUpperUp,
  ParamMouthLowerDown,
  ParamNoseSneer,
  ParamCheekPuff,
  ParamCheek,
  ParamBodyAngleX,
  ParamBodyAngleY,
  ParamBodyAngleZ,
  ParamBodyPosX,
  ParamBodyPosY,
  ParamBodyPosZ,
  ParamArmL,
  ParamArmR,
  ParamEarL,
  ParamEarR,
  ParamTailSide,
  ParamTailPos,
  ParamTailHeight,
  ParamTailWag,
  ParamBreath,
  ParamCatEarGlow,
  // Coupled Multi-Stage Pendulum Outputs
  ParamHairFront,
  ParamHairSide1,
  ParamHairSide2,
  ParamHairSideL1,
  ParamHairSideL2,
  ParamHairSideR1,
  ParamHairSideR2,
  ParamHairBack1,
  ParamHairBack2,
  ParamAhoge,
  ParamCatEarBounce,
  ParamEarTwitchL,
  ParamEarTwitchR,
  ParamEyeJellyX,
  ParamEyeJellyY,
  ParamLashWiggle,
  ParamSkirtSway,
  ParamRibbonSway,
  ParamTailSway,
  ParamBustX,
  ParamBustY,
  COUNT
};

inline constexpr size_t kParamCount = static_cast<size_t>(ParamId::COUNT);

struct ParamMeta {
  ParamId id;
  const char* name;
  float minVal;
  float maxVal;
  float defaultVal;
  bool readOnlyPhysics;
};

inline constexpr std::array<ParamMeta, kParamCount> kParamTable = {{
    {ParamId::ParamAngleX, "ParamAngleX", -30.0f, 30.0f, 0.0f, false},
    {ParamId::ParamAngleY, "ParamAngleY", -30.0f, 30.0f, 0.0f, false},
    {ParamId::ParamAngleZ, "ParamAngleZ", -30.0f, 30.0f, 0.0f, false},
    {ParamId::ParamEyeLOpen, "ParamEyeLOpen", 0.0f, 1.25f, 1.0f, false},
    {ParamId::ParamEyeROpen, "ParamEyeROpen", 0.0f, 1.25f, 1.0f, false},
    {ParamId::ParamEyeLSmile, "ParamEyeLSmile", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamEyeRSmile, "ParamEyeRSmile", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamEyeBallX, "ParamEyeBallX", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamEyeBallY, "ParamEyeBallY", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamEyeBallDiffX, "ParamEyeBallDiffX", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamEyeBallDiffY, "ParamEyeBallDiffY", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamEyeStarry, "ParamEyeStarry", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamBrowLY, "ParamBrowLY", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamBrowRY, "ParamBrowRY", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamBrowLAngle, "ParamBrowLAngle", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamBrowRAngle, "ParamBrowRAngle", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamBrowLForm, "ParamBrowLForm", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamBrowRForm, "ParamBrowRForm", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamMouthOpenY, "ParamMouthOpenY", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamMouthForm, "ParamMouthForm", -1.0f, 1.0f, 0.25f, false},
    {ParamId::ParamMouthFunnel, "ParamMouthFunnel", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamMouthPucker, "ParamMouthPucker", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamMouthX, "ParamMouthX", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamMouthTongueOut, "ParamMouthTongueOut", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamMouthPress, "ParamMouthPress", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamMouthShrug, "ParamMouthShrug", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamMouthUpperUp, "ParamMouthUpperUp", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamMouthLowerDown, "ParamMouthLowerDown", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamNoseSneer, "ParamNoseSneer", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamCheekPuff, "ParamCheekPuff", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamCheek, "ParamCheek", 0.0f, 1.0f, 0.22f, false},
    {ParamId::ParamBodyAngleX, "ParamBodyAngleX", -15.0f, 15.0f, 0.0f, false},
    {ParamId::ParamBodyAngleY, "ParamBodyAngleY", -10.0f, 10.0f, 0.0f, false},
    {ParamId::ParamBodyAngleZ, "ParamBodyAngleZ", -12.0f, 12.0f, 0.0f, false},
    {ParamId::ParamBodyPosX, "ParamBodyPosX", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamBodyPosY, "ParamBodyPosY", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamBodyPosZ, "ParamBodyPosZ", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamArmL, "ParamArmL", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamArmR, "ParamArmR", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamEarL, "ParamEarL", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamEarR, "ParamEarR", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamTailSide, "ParamTailSide", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamTailPos, "ParamTailPos", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamTailHeight, "ParamTailHeight", -1.0f, 1.0f, 0.0f, false},
    {ParamId::ParamTailWag, "ParamTailWag", 0.0f, 1.0f, 0.0f, false},
    {ParamId::ParamBreath, "ParamBreath", 0.0f, 1.0f, 0.5f, false},
    {ParamId::ParamCatEarGlow, "ParamCatEarGlow", 0.0f, 1.5f, 0.9f, false},
    {ParamId::ParamHairFront, "ParamHairFront", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamHairSide1, "ParamHairSide1", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamHairSide2, "ParamHairSide2", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamHairSideL1, "ParamHairSideL1", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamHairSideL2, "ParamHairSideL2", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamHairSideR1, "ParamHairSideR1", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamHairSideR2, "ParamHairSideR2", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamHairBack1, "ParamHairBack1", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamHairBack2, "ParamHairBack2", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamAhoge, "ParamAhoge", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamCatEarBounce, "ParamCatEarBounce", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamEarTwitchL, "ParamEarTwitchL", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamEarTwitchR, "ParamEarTwitchR", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamEyeJellyX, "ParamEyeJellyX", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamEyeJellyY, "ParamEyeJellyY", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamLashWiggle, "ParamLashWiggle", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamSkirtSway, "ParamSkirtSway", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamRibbonSway, "ParamRibbonSway", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamTailSway, "ParamTailSway", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamBustX, "ParamBustX", -1.2f, 1.2f, 0.0f, true},
    {ParamId::ParamBustY, "ParamBustY", -1.2f, 1.2f, 0.0f, true},
}};

struct ParamValues {
  std::array<float, kParamCount> v{};

  ParamValues() {
    for (size_t i = 0; i < kParamCount; ++i) {
      v[i] = kParamTable[i].defaultVal;
    }
  }

  float& operator[](ParamId id) { return v[static_cast<size_t>(id)]; }
  float operator[](ParamId id) const { return v[static_cast<size_t>(id)]; }
};

inline const std::unordered_map<std::string, ParamId>& ParamNameToIdMap() {
  static const auto kMap = []() {
    std::unordered_map<std::string, ParamId> m;
    m.reserve(kParamCount);
    for (const auto& meta : kParamTable) {
      m.emplace(meta.name, meta.id);
    }
    return m;
  }();
  return kMap;
}

inline std::optional<ParamId> ParamIdFromName(const std::string& name) {
  const auto& m = ParamNameToIdMap();
  auto it = m.find(name);
  if (it == m.end()) return std::nullopt;
  return it->second;
}

struct PartRect {
  float x = 0.0f;
  float y = 0.0f;
  float w = 1.0f;
  float h = 1.0f;
};

struct AlphaMap {
  int w = 0;
  int h = 0;
  std::vector<uint8_t> data;
  bool valid() const { return w > 0 && h > 0 && static_cast<int>(data.size()) == w * h; }
};

struct EyeGazeConfig {
  float irisX = 9.5f;
  float irisUpY = 6.5f;
  float irisDownY = 6.5f;
  float pupilX = 9.5f;
  float pupilUpY = 6.5f;
  float pupilDownY = 6.5f;
  float highlightMainX = 10.0f;
  float highlightMainY = 6.8f;
  float highlightSubX = 9.0f;
  float highlightSubY = 6.0f;
};

struct RenderConfig {
  float bangsShadowAlpha = 0.16f;
  float bangsShadowOffsetY = 7.0f;
  std::optional<float> collarTop;
  bool lashBend = true;
  bool mouthBend = true;
  bool mouthLine = false;
  std::optional<EyeGazeConfig> eyeGaze;
};

struct NeckKinematics {
  float rollFollow = 0.08f;
  float overTabRoll = 0.12f;
  float followX = 0.025f;
  float uprightOnBodyRoll = 1.0f;
  float pitchLengthScale = 0.08f;
  bool collarPinned = true;
};

struct HeadKinematics {
  bool skull3D = true;
  float turnRad = 0.66f;
  float turnSqueeze = 0.717f;
  float rollScale = 0.65f;
  float chinLockStrength = 0.68f;
  float chinLockStartV = 0.58f;
  bool noseProfileShadow = true;
  bool faceTurnPlaneShade = true;
};

struct HairKinematics {
  float backGravityRelax = 0.80f;
  float sideGravityRelax = 0.58f;
  bool chestDarkConstantWidth = true;
};

struct MouthKinematics {
  bool continuousBend = true;
  bool noTeeth = true;
  float tongueOutMinOpen = 0.30f;
};

struct EyesKinematics {
  bool lashBend = true;
  float overBangsLashAlpha = 0.28f;
  float overBangsBrowAlpha = 0.68f;
};

struct KinematicsConfig {
  NeckKinematics neck;
  HeadKinematics head;
  HairKinematics hair;
  MouthKinematics mouth;
  EyesKinematics eyes;
};

struct BustConfig {
  float leftX = 0.0f;
  float leftY = 0.0f;
  float rightX = 0.0f;
  float rightY = 0.0f;
  float radiusX = 40.0f;
  float radiusY = 38.0f;
  float amount = 0.0f;
};

struct FaceTurnConfig {
  float chinHeight = 1.0f;
  bool hasNeckJoin = false;
  float neckJoinX = 0.0f;
  float neckJoinY = 0.0f;
};

struct ExpressionAxesConfig {
  float closedMouthDeg = 0.0f;
  float openMouthDeg = 0.0f;
};

struct AngleOpacityAxisRule {
  float minOpacity = 0.0f;
  float maxOpacity = 1.0f;
  std::optional<float> fadeInStart;
  std::optional<float> fadeInEnd;
  std::optional<float> fadeOutStart;
  std::optional<float> fadeOutEnd;
};

struct PartAngleOpacity {
  std::optional<AngleOpacityAxisRule> x;
  std::optional<AngleOpacityAxisRule> y;
};

struct PartZShiftByAngleX {
  float neg = 0.0f;
  float pos = 0.0f;
  float threshold = 12.0f;
};

struct PartGrip {
  std::string part;
  float atX = 0.0f;
  float atY = 0.0f;
};

// ---------------------------------------------------------------------------
// Unified Spine-Compatible Skeleton, IK, Transform Constraints, Slots & Clips
// ---------------------------------------------------------------------------

enum class BoneInheritMode : uint8_t {
  Normal = 0,
  OnlyTranslation = 1,
  NoRotationOrReflection = 2,
  NoScale = 3,
  NoScaleOrReflection = 4,
};

enum class BoneChannel : uint8_t {
  X = 0,
  Y = 1,
  Rotation = 2,
  ScaleX = 3,
  ScaleY = 4,
  ShearX = 5,
  ShearY = 6,
};

struct BoneParamBinding {
  ParamId param = ParamId::ParamAngleX;
  BoneChannel channel = BoneChannel::Rotation;
  float scale = 1.0f;
  float offset = 0.0f;
  float minVal = -1e6f;
  float maxVal = 1e6f;
  bool clamp = false;
};

struct BoneDef {
  std::string id;
  std::string parent;
  int parentIndex = -1;
  float x = 0.0f;
  float y = 0.0f;
  float rotation = 0.0f;  // degrees (canvas Y-down: +CW)
  float scaleX = 1.0f;
  float scaleY = 1.0f;
  float shearX = 0.0f;
  float shearY = 0.0f;
  float length = 0.0f;
  BoneInheritMode inherit = BoneInheritMode::Normal;
  std::vector<BoneParamBinding> paramBindings;
};

struct IkConstraintDef {
  std::string id;
  std::vector<std::string> bones;  // 1 or 2 bone IDs
  std::vector<int> boneIndices;
  std::string target;
  int targetIndex = -1;
  int bendDirection = 1;  // +1 or -1
  float mix = 1.0f;
  float softness = 0.0f;
  bool compress = false;
  bool stretch = false;
  bool uniform = false;
  int order = 0;
};

struct TransformConstraintDef {
  std::string id;
  std::vector<std::string> bones;
  std::vector<int> boneIndices;
  std::string target;
  int targetIndex = -1;
  float rotateMix = 0.0f;
  float translateMix = 0.0f;
  float scaleMix = 0.0f;
  float shearMix = 0.0f;
  float offsetRotation = 0.0f;
  float offsetX = 0.0f;
  float offsetY = 0.0f;
  float offsetScaleX = 0.0f;
  float offsetScaleY = 0.0f;
  float offsetShearY = 0.0f;
  bool local = false;
  bool relative = false;
  int order = 0;
};

struct SlotDef {
  std::string id;
  std::string bone;
  int boneIndex = -1;
  std::string defaultAttachment;
  std::vector<std::string> attachments;
};

struct SkinDef {
  std::string id;
  std::string name;
  std::unordered_map<std::string, std::string> slotAttachments;
};

enum class KeyCurveType : uint8_t {
  Linear = 0,
  Stepped = 1,
  EaseInOut = 2,
  Bezier = 3,
};

struct ScalarKeyframe {
  float t = 0.0f;
  float v = 0.0f;
  KeyCurveType curve = KeyCurveType::Linear;
  float cx1 = 0.25f;
  float cy1 = 0.0f;
  float cx2 = 0.75f;
  float cy2 = 1.0f;
};

struct SlotKeyframe {
  float t = 0.0f;
  std::string attachment;
};

struct BoneClipTrack {
  std::string boneId;
  int boneIndex = -1;
  std::vector<ScalarKeyframe> rotate;
  std::vector<ScalarKeyframe> translateX;
  std::vector<ScalarKeyframe> translateY;
  std::vector<ScalarKeyframe> scaleX;
  std::vector<ScalarKeyframe> scaleY;
  std::vector<ScalarKeyframe> shearX;
  std::vector<ScalarKeyframe> shearY;
};

struct SlotClipTrack {
  std::string slotId;
  std::vector<SlotKeyframe> frames;
};

struct ParamClipTrack {
  ParamId param = ParamId::ParamAngleX;
  std::vector<ScalarKeyframe> frames;
};

struct SkeletonClipDef {
  std::string id;
  std::string name;
  float duration = 1.0f;
  bool loop = true;
  std::vector<BoneClipTrack> boneTracks;
  std::vector<SlotClipTrack> slotTracks;
  std::vector<ParamClipTrack> paramTracks;
};

struct RigSkeletonSpec {
  bool present = false;
  std::vector<BoneDef> bones;
  std::vector<IkConstraintDef> ikConstraints;
  std::vector<TransformConstraintDef> transformConstraints;
  std::vector<SlotDef> slots;
  std::vector<SkinDef> skins;
  std::string defaultSkin;
  std::vector<SkeletonClipDef> clips;
};

struct PartCustomMesh {
  std::vector<float> xy;        // canvas-space vertex positions (2 * vertCount)
  std::vector<float> uv;        // [0..1] texture UV coords over cropped layer (2 * vertCount)
  std::vector<uint32_t> indices;  // triangle list indices (3 * triCount)
};

struct VertexSkinInfluence4 {
  std::array<uint16_t, 4> boneIdx = {0, 0, 0, 0};
  std::array<float, 4> localX = {0.0f, 0.0f, 0.0f, 0.0f};
  std::array<float, 4> localY = {0.0f, 0.0f, 0.0f, 0.0f};
  std::array<float, 4> weight = {0.0f, 0.0f, 0.0f, 0.0f};
};

struct PartSkinningSpec {
  std::string mode;  // "" | "rigid" | "auto-chain" | "explicit"
  std::string bone;
  std::vector<std::string> bones;
  float falloff = 1.25f;
  bool hybrid = true;  // true: compose bone delta over Live2D deform; false: direct Spine LBS world pose
  std::vector<VertexSkinInfluence4> explicitVerts;
};

struct Head9AxisGridPose {
  bool present = false;
  std::array<float, 16> dx{};
  std::array<float, 16> dy{};
};

struct Head9AxisGridSet {
  Head9AxisGridPose center;
  Head9AxisGridPose left;
  Head9AxisGridPose right;
  Head9AxisGridPose up;
  Head9AxisGridPose down;
  Head9AxisGridPose upLeft;
  Head9AxisGridPose upRight;
  Head9AxisGridPose downLeft;
  Head9AxisGridPose downRight;
};

struct Head9AxisGroupDeform {
  std::string group;
  Head9AxisGridSet gridSet;
  std::optional<PartRect> bounds;
  std::vector<std::string> exclude;
};

struct RigHead9AxisConfig {
  bool present = false;
  float parallaxScale = 1.0f;
  std::vector<Head9AxisGroupDeform> groups;
  std::unordered_map<std::string, Head9AxisGridSet> parts;
};

struct PartMeta {
  std::string id;
  std::string name;
  std::string nameZh;
  std::string group;
  std::string src;
  std::string layer;
  std::string attach;
  float zIndex = 0.0f;
  float pivotX = 0.0f;
  float pivotY = 0.0f;
  PartRect bounds;
  int meshCols = 4;
  int meshRows = 4;
  bool visible = true;
  float opacity = 1.0f;
  LayerBlendMode blendMode = LayerBlendMode::Normal;
  bool blendModeExplicit = false;
  std::string clipBy;
  std::optional<PartGrip> grip;
  std::optional<PartAngleOpacity> angleOpacity;
  std::optional<PartZShiftByAngleX> zShiftByAngleX;
  float physicsScale = 1.0f;
  bool overBangs = true;
  bool glowOverlay = false;
  float glowPhase = 0.0f;
  // Optional Spine-compatible skeletal attachment, slot/skin membership, skinning & custom polygon mesh
  std::string bone;
  std::string slot;
  std::string attachment;
  std::optional<PartSkinningSpec> skinning;
  std::optional<PartCustomMesh> customMesh;
};

enum class ExpressionBlendMode : uint8_t {
  Overwrite = 0,
  Add = 1,
  Multiply = 2,
};

struct ExpressionParamOp {
  float value = 0.0f;
  ExpressionBlendMode blend = ExpressionBlendMode::Overwrite;
};

struct ExpressionPreset {
  std::string id;
  std::string name;
  std::string nameZh;
  std::unordered_map<ParamId, float> params;
  std::unordered_map<std::string, ExpressionParamOp> rawParams;
  std::unordered_map<std::string, bool> partVisibility;
};

struct Moc3MotionSpec {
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

struct Moc3VtubeParamBinding {
  std::string input;
  std::string outputLive2D;
  float inputMin = -1.0f;
  float inputMax = 1.0f;
  float outputMin = -1.0f;
  float outputMax = 1.0f;
  bool clampInput = false;
  bool clampOutput = false;
  bool useBreathing = false;
  bool useBlinking = false;
};

struct Moc3RuntimeSpec {
  bool enabled = false;
  std::string moc3;
  std::vector<std::string> textures;
  std::string physics3;
  std::string pose3;
  std::string idleMotion;
  float physicsFps = 0.0f;
  float physicsStrengthScale = 1.0f;
  bool usePositionMovement = false;
  float posMoveX = 0.0f;
  float posMoveY = 0.0f;
  float posMoveZ = 0.0f;
  std::vector<std::string> eyeBlinkParams;
  std::vector<std::string> lipSyncParams;
  std::vector<Moc3MotionSpec> motions;
  std::vector<Moc3VtubeParamBinding> vtubeParamBindings;
};

struct PendulumNodeConfig {
  float length = 1.0f;
  float reaction = 1.0f;
  float damping = 5.0f;
  float stiffness = 40.0f;
  float scale = 1.0f;
};

struct PendulumAsymmetry {
  bool enabled = false;
  float outwardSign = 1.0f;
  float inwardKnee = 0.16f;
  float inwardSpan = 0.14f;
  float approachStart = 0.45f;
};

struct PendulumSoftLimits {
  float outKnee = 0.70f;
  float outLimit = 1.25f;
  float brakeStart = 0.52f;
  float brakeEnd = 1.18f;
  float springKnee = 0.84f;
};

struct PhysicsChainSpec {
  std::vector<PendulumNodeConfig> nodes;
  PendulumAsymmetry asymmetry;
};

struct PhysicsConfig {
  bool enabled = true;
  float hairStiffness = 1.0f;
  float hairDamping = 0.72f;
  float eyeJellyIntensity = 1.0f;
  float clothIntensity = 1.15f;
  float earBounce = 1.1f;
  float bustIntensity = 1.0f;
  float bustSoftness = 1.0f;
  bool breathEnabled = true;
  float breathSpeed = 1.0f;
  float breathAmp = 1.0f;
  bool autoBlink = true;
  float blinkInterval = 3.4f;
  bool ledPulse = true;
  float dragPhysicsStrength = 1.0f;
};

struct PhysicsSpec {
  PhysicsConfig defaults;
  PendulumSoftLimits softLimits;
  std::unordered_map<std::string, PhysicsChainSpec> chains;
};

struct RigManifest {
  std::string format = "langcore-rig";
  std::string version = "1.0.0";
  std::string id;
  std::string modelName;
  std::string rigVersion;
  float canvasWidth = 996.0f;
  float canvasHeight = 1328.0f;
  float headPivotX = 0.0f;
  float headPivotY = 0.0f;
  float neckPivotX = 0.0f;
  float neckPivotY = 0.0f;
  float eyeLCenterX = 0.0f;
  float eyeLCenterY = 0.0f;
  float eyeRCenterX = 0.0f;
  float eyeRCenterY = 0.0f;
  float mouthCenterX = 0.0f;
  float mouthCenterY = 0.0f;
  std::optional<BustConfig> bust;
  std::optional<FaceTurnConfig> faceTurn;
  std::optional<ExpressionAxesConfig> expressionAxes;
  RenderConfig render;
  KinematicsConfig kinematics;
  PhysicsSpec physics;
  RigHead9AxisConfig head9Axis;
  std::string head9AxisRef;
  std::string sourcePsd;
  Moc3RuntimeSpec moc3Runtime;
  RigSkeletonSpec skeleton;
  std::vector<ExpressionPreset> expressions;
  std::vector<PartMeta> parts;
};

struct ViewConfig {
  float zoom = 1.0f;
  float panX = 0.0f;
  float panY = 0.0f;
  bool transparentBg = false;
  bool checkerboardBg = false;  // Render opaque Valance checkerboard onto targetRtv (for native FLIP_DISCARD stage)
  bool checkerboardDark = false;
  bool showMeshWireframe = false;
  bool showSkeletonOverlay = false;
  bool head9AxisEnabled = true;
  bool renderPaused = false;
  bool bakeCoMovingStacks = true;
  bool staticCacheEnabled = true;
  int staticCacheTier = 1;       // 0 = off, 1 = balanced (anti-thrash), 2 = aggressive (4K heavy)
  int partialDeformTier = 1;     // 0 = off (full every frame), 1 = balanced (14-domain), 2 = eco
  bool zeroSubmitSkip = true;    // Skip D3D11 draw/present when frame has zero visual delta
  int deformThreads = 0;         // 0 = auto, 1 = single-thread (game-safe), 2/4 = worker cap
  uint32_t maxTextureSize = 0;  // 0 = Native full resolution; e.g. 1024/2048/4096 caps max texture edge
  float bgR = 0.957f;
  float bgG = 0.965f;
  float bgB = 0.984f;
};

struct PostFxConfig {
  bool enabled = false;
  bool applyToObs = true;
  std::string preset = "none";  // none | anime_bloom | cyber_neon | crt_retro | manga_ink | dreamy_pastel | custom
  float intensity = 1.0f;

  // Lightweight built-in uber shader & optional 1/4-res bloom controls
  float bloomIntensity = 0.0f;
  float bloomThreshold = 0.72f;
  float bloomRadius = 1.25f;
  float outlineWidth = 0.0f;
  float outlineGlow = 0.0f;  // 0 = solid cel outline, 1 = soft additive aura/rim
  float outlineR = 0.14f;
  float outlineG = 0.86f;
  float outlineB = 0.90f;
  float chromaticAberration = 0.0f;
  float scanlineIntensity = 0.0f;
  float vignette = 0.0f;
  float saturation = 1.0f;
  float contrast = 1.0f;
  float temperature = 0.0f;
  float grain = 0.0f;
  float halftone = 0.0f;

  // Optional custom hot-reloadable HLSL pixel shader (.hlsl)
  std::string customShaderPath;
  std::array<float, 4> customParams = {0.5f, 0.5f, 0.5f, 0.5f};
};

}  // namespace langrig
