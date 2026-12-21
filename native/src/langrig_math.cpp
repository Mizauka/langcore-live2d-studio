#include "langrig_math.hpp"

#include <algorithm>
#include <cctype>
#include <limits>

namespace langrig {

namespace {

inline bool StartsWith(std::string_view s, std::string_view prefix) {
  return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

inline bool EndsWith(std::string_view s, std::string_view suffix) {
  return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

inline bool Contains(std::string_view s, std::string_view needle) {
  return s.find(needle) != std::string_view::npos;
}

float DetectSideSign(std::string_view id) {
  for (size_t i = 0; i < id.size(); ++i) {
    char c = id[i];
    if (c != 'L' && c != 'R') continue;
    const bool prevOk = (i == 0) || (id[i - 1] == '_');
    const bool nextOk = (i + 1 == id.size()) || (id[i + 1] == '_') ||
                        (std::isdigit(static_cast<unsigned char>(id[i + 1])) != 0);
    if (prevOk && nextOk) {
      return c == 'L' ? 1.0f : -1.0f;
    }
  }
  return 0.0f;
}

inline constexpr float kTurnRows[15] = {
    0.0f, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f,
    0.8f, 0.85f, 0.9f, 0.94f, 0.97f, 0.99f, 1.0f};

inline constexpr float kTurnNear[10][15] = {
    {0.172f, 0.173f, 0.176f, 0.166f, 0.134f, 0.109f, 0.101f, 0.097f, 0.094f, 0.092f, 0.088f, 0.097f, 0.111f, 0.128f, 0.133f},
    {0.268f, 0.330f, 0.340f, 0.331f, 0.286f, 0.228f, 0.205f, 0.198f, 0.189f, 0.188f, 0.179f, 0.199f, 0.232f, 0.257f, 0.275f},
    {0.117f, 0.143f, 0.151f, 0.149f, 0.130f, 0.108f, 0.090f, 0.081f, 0.083f, 0.087f, 0.090f, 0.105f, 0.113f, 0.130f, 0.136f},
    {0.182f, 0.276f, 0.298f, 0.294f, 0.268f, 0.219f, 0.181f, 0.163f, 0.169f, 0.177f, 0.181f, 0.206f, 0.230f, 0.263f, 0.282f},
    {0.055f, 0.114f, 0.130f, 0.131f, 0.124f, 0.107f, 0.082f, 0.063f, 0.072f, 0.080f, 0.092f, 0.104f, 0.119f, 0.131f, 0.145f},
    {0.111f, 0.228f, 0.260f, 0.262f, 0.251f, 0.214f, 0.163f, 0.127f, 0.143f, 0.158f, 0.179f, 0.205f, 0.231f, 0.265f, 0.282f},
    {0.013f, 0.065f, 0.082f, 0.087f, 0.087f, 0.073f, 0.058f, 0.046f, 0.053f, 0.060f, 0.069f, 0.078f, 0.099f, 0.126f, 0.139f},
    {0.009f, 0.124f, 0.163f, 0.175f, 0.175f, 0.153f, 0.121f, 0.095f, 0.099f, 0.109f, 0.119f, 0.133f, 0.175f, 0.233f, 0.273f},
    {-0.056f, 0.016f, 0.038f, 0.048f, 0.049f, 0.042f, 0.034f, 0.034f, 0.038f, 0.043f, 0.046f, 0.048f, 0.081f, 0.125f, 0.140f},
    {-0.108f, 0.030f, 0.070f, 0.096f, 0.102f, 0.096f, 0.076f, 0.068f, 0.064f, 0.067f, 0.070f, 0.057f, 0.073f, 0.163f, 0.226f},
};

inline constexpr float kTurnFar[10][15] = {
    {0.130f, 0.056f, 0.025f, 0.012f, 0.007f, 0.012f, 0.017f, 0.041f, 0.062f, 0.072f, 0.081f, 0.091f, 0.108f, 0.121f, 0.127f},
    {0.216f, 0.115f, 0.080f, 0.065f, 0.062f, 0.067f, 0.071f, 0.114f, 0.148f, 0.159f, 0.177f, 0.196f, 0.225f, 0.249f, 0.264f},
    {0.054f, 0.034f, 0.011f, 0.002f, 0.002f, 0.005f, 0.010f, 0.033f, 0.056f, 0.063f, 0.072f, 0.084f, 0.107f, 0.121f, 0.130f},
    {0.126f, 0.080f, 0.056f, 0.049f, 0.050f, 0.057f, 0.060f, 0.097f, 0.136f, 0.143f, 0.163f, 0.185f, 0.220f, 0.248f, 0.266f},
    {0.037f, 0.006f, -0.005f, -0.006f, -0.004f, 0.002f, 0.007f, 0.023f, 0.050f, 0.056f, 0.061f, 0.081f, 0.104f, 0.121f, 0.129f},
    {0.081f, 0.033f, 0.028f, 0.032f, 0.037f, 0.048f, 0.051f, 0.080f, 0.125f, 0.131f, 0.139f, 0.173f, 0.213f, 0.251f, 0.266f},
    {-0.022f, -0.042f, -0.048f, -0.048f, -0.039f, -0.034f, -0.021f, 0.004f, 0.034f, 0.039f, 0.041f, 0.063f, 0.096f, 0.117f, 0.129f},
    {-0.029f, -0.061f, -0.059f, -0.049f, -0.032f, -0.022f, -0.005f, 0.049f, 0.093f, 0.097f, 0.110f, 0.150f, 0.208f, 0.249f, 0.267f},
    {-0.038f, -0.079f, -0.086f, -0.083f, -0.067f, -0.063f, -0.046f, -0.017f, 0.015f, 0.024f, 0.030f, 0.048f, 0.078f, 0.113f, 0.132f},
    {-0.088f, -0.141f, -0.133f, -0.116f, -0.090f, -0.077f, -0.046f, 0.020f, 0.060f, 0.067f, 0.087f, 0.130f, 0.192f, 0.248f, 0.272f},
};

inline constexpr float kEyeSway[5] = {1.11f, 1.02f, 0.955f, 0.79f, 0.63f};
inline constexpr float kNoseSway[5] = {1.13f, 1.05f, 0.99f, 0.88f, 0.79f};
inline constexpr float kMouthSway[5] = {1.08f, 1.04f, 0.99f, 0.93f, 0.875f};
inline constexpr float kTiltUp = 0.154f;
inline constexpr float kTiltDown = 0.906f;
inline constexpr float kEyeOpenUp = -0.016f;
inline constexpr float kEyeOpenDown = 0.111f;
inline constexpr float kEyeFarUp = 0.064f;
inline constexpr float kEyeFarDown = 0.075f;
inline constexpr float kEyeNearDown = 0.032f;

float SampleTurnRows(const float* t, float f) {
  f = Clamp01(f);
  int i = 0;
  while (i < 13 && kTurnRows[i + 1] < f) ++i;
  const float g0 = kTurnRows[i];
  const float g1 = kTurnRows[i + 1];
  return t[i] + (t[i + 1] - t[i]) * (f - g0) / (g1 - g0);
}

float TurnShift(const float t[10][15], float yaw, float pitch, float f) {
  const float a = std::min(1.0f, std::fabs(yaw));
  const float pt = (ClampF(pitch, -1.0f, 1.0f) + 1.0f) * 2.0f;
  const int pi = std::min(3, static_cast<int>(std::floor(pt)));
  const float pf = pt - static_cast<float>(pi);
  auto at = [&](int row) {
    const float half = SampleTurnRows(t[row * 2], f);
    if (a <= 0.5f) return half * a * 2.0f;
    return half + (SampleTurnRows(t[row * 2 + 1], f) - half) * (a * 2.0f - 1.0f);
  };
  return at(pi) + (at(pi + 1) - at(pi)) * pf;
}

float SampleTable5(const float t[5], float f) {
  const float x = Clamp01(f) * 4.0f;
  const int i = std::min(3, static_cast<int>(std::floor(x)));
  return t[i] + (t[i + 1] - t[i]) * (x - static_cast<float>(i));
}

float SignF(float v) {
  return v > 0.0f ? 1.0f : (v < 0.0f ? -1.0f : 0.0f);
}

constexpr float kStrandBrakeCritMult = 2.35f;
constexpr float kStrandVelScale = 0.85f;
constexpr float kStrandSpringCushion = 0.40f;
constexpr float kStrandLimitStiffness = 7.0f;
constexpr float kStrandSubstep = 1.0f / 480.0f;

}  // namespace

float SoftClamp(float value, float limit, float kneeRatio) {
  if (!std::isfinite(value) || value == 0.0f || !std::isfinite(limit) || limit <= 0.0f) return 0.0f;
  const float r = ClampF(kneeRatio, 0.0f, 0.99f);
  const float av = std::fabs(value);
  const float knee = limit * r;
  if (av <= knee) return value;
  const float span = limit - knee;
  const float eased = knee + span * std::tanh((av - knee) / span);
  return value < 0.0f ? -eased : eased;
}

bool IsTongueOutPartId(std::string_view id) {
  return StartsWith(id, "mouth_tongue_out");
}

bool IsInnerTonguePartId(std::string_view id) {
  return StartsWith(id, "mouth_tongue") && !IsTongueOutPartId(id);
}

bool IsCavityTonguePartId(std::string_view id) {
  return StartsWith(id, "mouth_cavity_tongue");
}

bool IsClosedEyePartId(std::string_view id) {
  return StartsWith(id, "eye_L_closed") || StartsWith(id, "eye_R_closed");
}

bool IsStarryEyePartId(std::string_view id) {
  return StartsWith(id, "eye_L_starry") || StartsWith(id, "eye_R_starry");
}

bool IsTailPartId(std::string_view id) {
  return id == "tail" || StartsWith(id, "tail_") || StartsWith(id, "whale_tail");
}

float NormalizeManifestPartOpacity(std::string_view id, float rawOpacity) {
  float op = std::isfinite(rawOpacity) ? Clamp01(rawOpacity) : 1.0f;
  if (op <= 0.001f && (IsClosedEyePartId(id) || IsStarryEyePartId(id) || IsTongueOutPartId(id))) {
    return 1.0f;
  }
  return op;
}

ClassifiedPart ClassifyPartRole(const PartMeta& meta) {
  if (!meta.attach.empty()) {
    if (meta.attach == "head") return {PartRole::PROP_HEAD, 0.0f, true};
    if (meta.attach == "head_float") return {PartRole::PROP_FLOAT, 0.0f, false};
    if (meta.attach == "shoulder_L") return {PartRole::PROP_SHOULDER, 1.0f, false};
    if (meta.attach == "shoulder_R") return {PartRole::PROP_SHOULDER, -1.0f, false};
    if (meta.attach == "hand_L") return {PartRole::ARM_LIMB, 1.0f, false};
    if (meta.attach == "hand_R") return {PartRole::ARM_LIMB, -1.0f, false};
  }

  const std::string_view id = meta.id;
  float sideSign = DetectSideSign(id);

  if (StartsWith(id, "prop_")) {
    if (Contains(id, "hat") || Contains(id, "helmet")) return {PartRole::PROP_HEAD, 0.0f, true};
    if (Contains(id, "hand") || Contains(id, "rice") || Contains(id, "basin")) {
      return {PartRole::PROP_HAND, sideSign, false};
    }
    return {PartRole::PROP_FLOAT, sideSign, false};
  }

  if (StartsWith(id, "eye_L_") || StartsWith(id, "eye_R_")) {
    sideSign = StartsWith(id, "eye_L_") ? 1.0f : -1.0f;
    if (IsClosedEyePartId(id)) {
      return {PartRole::EYE_CLOSED, sideSign, id == "eye_L_closed" || id == "eye_R_closed"};
    }
    if (StartsWith(id, "eye_L_sclera") || StartsWith(id, "eye_R_sclera")) {
      return {PartRole::EYE_SCLERA, sideSign, id == "eye_L_sclera" || id == "eye_R_sclera"};
    }
    const std::string_view pupilStem = sideSign > 0.0f ? "eye_L_pupil" : "eye_R_pupil";
    const std::string_view irisPupilStem = sideSign > 0.0f ? "eye_L_iris_pupil" : "eye_R_iris_pupil";
    if (id == pupilStem || StartsWith(id, std::string(pupilStem) + "_") ||
        id == irisPupilStem || StartsWith(id, std::string(irisPupilStem) + "_")) {
      return {PartRole::EYE_PUPIL, sideSign, id == pupilStem || id == irisPupilStem};
    }
    if (StartsWith(id, "eye_L_iris") || StartsWith(id, "eye_R_iris")) {
      return {PartRole::EYE_IRIS, sideSign, id == "eye_L_iris" || id == "eye_R_iris"};
    }
    if (StartsWith(id, "eye_L_highlight_main") || StartsWith(id, "eye_R_highlight_main")) {
      return {PartRole::EYE_HIGHLIGHT_MAIN, sideSign,
              id == "eye_L_highlight_main" || id == "eye_R_highlight_main"};
    }
    if (StartsWith(id, "eye_L_highlight_sub") || StartsWith(id, "eye_R_highlight_sub")) {
      return {PartRole::EYE_HIGHLIGHT_SUB, sideSign,
              id == "eye_L_highlight_sub" || id == "eye_R_highlight_sub"};
    }
    if (IsStarryEyePartId(id)) {
      return {PartRole::EYE_STARRY, sideSign, id == "eye_L_starry" || id == "eye_R_starry"};
    }
    if (StartsWith(id, "eye_L_lashes_upper") || StartsWith(id, "eye_R_lashes_upper")) {
      return {PartRole::EYE_LASHES_UPPER, sideSign,
              id == "eye_L_lashes_upper" || id == "eye_R_lashes_upper"};
    }
    if (StartsWith(id, "eye_L_lashes_lower") || StartsWith(id, "eye_R_lashes_lower")) {
      return {PartRole::EYE_LASHES_LOWER, sideSign,
              id == "eye_L_lashes_lower" || id == "eye_R_lashes_lower"};
    }
    if (StartsWith(id, "eye_L_crease") || StartsWith(id, "eye_R_crease")) {
      return {PartRole::EYE_CREASE, sideSign, id == "eye_L_crease" || id == "eye_R_crease"};
    }
    return {PartRole::EYE_GENERIC, sideSign, false};
  }

  if (StartsWith(id, "mouth_")) {
    if (StartsWith(id, "mouth_closed") || StartsWith(id, "mouth_corner_shadow")) {
      return {PartRole::MOUTH_CLOSED, 0.0f, id == "mouth_closed"};
    }
    if (StartsWith(id, "mouth_pout")) {
      return {PartRole::MOUTH_POUT, 0.0f, id == "mouth_pout"};
    }
    if (StartsWith(id, "mouth_cavity") || StartsWith(id, "mouth_lip_open")) {
      return {PartRole::MOUTH_CAVITY, 0.0f, id == "mouth_cavity" || id == "mouth_lip_open"};
    }
    if (StartsWith(id, "mouth_teeth")) {
      return {PartRole::MOUTH_TEETH, 0.0f, id == "mouth_teeth"};
    }
    if (IsTongueOutPartId(id)) {
      return {PartRole::MOUTH_TONGUE_OUT, 0.0f, id == "mouth_tongue_out"};
    }
    if (StartsWith(id, "mouth_tongue")) {
      return {PartRole::MOUTH_TONGUE, 0.0f, id == "mouth_tongue"};
    }
    return {PartRole::MOUTH_GENERIC, 0.0f, false};
  }

  if (StartsWith(id, "brow_L")) return {PartRole::BROW, 1.0f, id == "brow_L"};
  if (StartsWith(id, "brow_R")) return {PartRole::BROW, -1.0f, id == "brow_R"};
  if (StartsWith(id, "nose")) return {PartRole::NOSE, 0.0f, id == "nose"};
  if (StartsWith(id, "ear_L") || StartsWith(id, "ear_R")) {
    sideSign = StartsWith(id, "ear_L") ? 1.0f : -1.0f;
    return {PartRole::EAR, sideSign, id == "ear_L" || id == "ear_R"};
  }
  if (id == "face_base") return {PartRole::FACE_BASE, 0.0f, true};
  if (StartsWith(id, "face_")) return {PartRole::FACE_EXTRA, sideSign, false};
  if (StartsWith(id, "blush")) return {PartRole::BLUSH, sideSign, id == "blush"};

  if (StartsWith(id, "cat_ear_L") || StartsWith(id, "cat_ear_R")) {
    sideSign = StartsWith(id, "cat_ear_L") ? 1.0f : -1.0f;
    return {PartRole::CAT_EAR, sideSign, id == "cat_ear_L" || id == "cat_ear_R"};
  }
  if (StartsWith(id, "head_fin_L") || StartsWith(id, "head_fin_R") ||
      StartsWith(id, "fin_L") || StartsWith(id, "fin_R")) {
    sideSign = Contains(id, "_L") ? 1.0f : -1.0f;
    return {PartRole::HEAD_FIN, sideSign, id == "head_fin_L" || id == "head_fin_R"};
  }
  if (id == "glasses" || StartsWith(id, "glasses_") || StartsWith(id, "prop_glasses")) {
    return {PartRole::GLASSES, 0.0f, id == "glasses"};
  }
  if (StartsWith(id, "maid_headdress") || StartsWith(id, "headdress_") || StartsWith(id, "bow_head_")) {
    return {PartRole::MAID_HEADDRESS, sideSign, id == "maid_headdress" || id == "maid_headdress_base"};
  }
  if (StartsWith(id, "butterfly_L") || StartsWith(id, "butterfly_R")) {
    sideSign = StartsWith(id, "butterfly_L") ? 1.0f : -1.0f;
    return {PartRole::BUTTERFLY, sideSign, id == "butterfly_L" || id == "butterfly_R"};
  }

  if (id == "back_hair") return {PartRole::BACK_HAIR_WARP, 0.0f, true};
  if (StartsWith(id, "hair_back_") || StartsWith(id, "back_hair_")) {
    return {PartRole::HAIR_BACK_STRAND, sideSign, id == "hair_back_core" || id == "hair_back_sheen"};
  }
  if (StartsWith(id, "twintail_L") || StartsWith(id, "twintail_R")) {
    sideSign = StartsWith(id, "twintail_L") ? 1.0f : -1.0f;
    return {PartRole::TWINTAIL, sideSign, id == "twintail_L" || id == "twintail_R"};
  }
  if (StartsWith(id, "hair_side_L") || StartsWith(id, "hair_side_R")) {
    sideSign = StartsWith(id, "hair_side_L") ? 1.0f : -1.0f;
    return {PartRole::HAIR_SIDE, sideSign, id == "hair_side_L" || id == "hair_side_R"};
  }
  if (StartsWith(id, "hair_bangs")) return {PartRole::HAIR_BANGS, sideSign, id == "hair_bangs"};
  if (StartsWith(id, "ahoge")) return {PartRole::AHOGE, sideSign, id == "ahoge"};

  if (IsTailPartId(id)) {
    return {PartRole::TAIL, sideSign,
            id == "tail" || id == "tail_base" || id == "whale_tail" || id == "whale_tail_base"};
  }

  if (id == "body_inner") return {PartRole::BODY_INNER, 0.0f, true};
  if (StartsWith(id, "neck_shadow")) return {PartRole::NECK_SHADOW, 0.0f, id == "neck_shadow"};
  if (StartsWith(id, "body_")) return {PartRole::BODY_GENERIC, sideSign, false};
  if (StartsWith(id, "jacket_torso")) return {PartRole::JACKET_TORSO, sideSign, id == "jacket_torso"};
  if (id == "skirt_pleated") return {PartRole::SKIRT_PLEATED, 0.0f, true};
  if (StartsWith(id, "skirt_") || StartsWith(id, "apron_") || StartsWith(id, "lace_")) {
    return {PartRole::CLOTH_SWAY, sideSign, false};
  }
  if (StartsWith(id, "strap_")) {
    float s = sideSign != 0.0f ? sideSign : (Contains(id, "_L") ? 1.0f : -1.0f);
    return {PartRole::STRAP, s, id == "strap_L" || id == "strap_R"};
  }
  if (StartsWith(id, "hip_pouch_")) {
    return {PartRole::HIP_POUCH, sideSign, id == "hip_pouch_ribbon_L"};
  }
  if (StartsWith(id, "waist_ribbon") || StartsWith(id, "bow_waist_")) {
    return {PartRole::WAIST_RIBBON, sideSign, id == "waist_ribbon"};
  }
  if (StartsWith(id, "ribbon_")) {
    return {PartRole::RIBBON, sideSign, id == "ribbon_R"};
  }
  if (StartsWith(id, "arm_L") || StartsWith(id, "arm_R") ||
      StartsWith(id, "sleeve_") || StartsWith(id, "hand_")) {
    if (sideSign == 0.0f) {
      sideSign = Contains(id, "left") ? 1.0f : (Contains(id, "right") ? -1.0f : 1.0f);
    }
    return {PartRole::ARM_LIMB, sideSign, id == "arm_L" || id == "arm_R"};
  }
  if (StartsWith(id, "leg_") || StartsWith(id, "shoe_")) {
    return {PartRole::LOWER_BODY, sideSign, false};
  }
  if (StartsWith(id, "bodice_") || StartsWith(id, "collar_") || StartsWith(id, "brooch") ||
      StartsWith(id, "badge_") || StartsWith(id, "shoulder_lace_")) {
    return {PartRole::CHEST_ACCESSORY, sideSign, false};
  }
  if (meta.group == "head" || meta.group == "face" || meta.group == "hair") {
    return {PartRole::FALLBACK_HEAD, sideSign, false};
  }
  return {PartRole::FALLBACK_BODY, sideSign, false};
}

bool IsHeadAttachedRole(PartRole role) {
  switch (role) {
    case PartRole::TWINTAIL:
    case PartRole::BUTTERFLY:
    case PartRole::BACK_HAIR_WARP:
    case PartRole::HAIR_BACK_STRAND:
    case PartRole::CAT_EAR:
    case PartRole::HEAD_FIN:
    case PartRole::MAID_HEADDRESS:
    case PartRole::GLASSES:
    case PartRole::EAR:
    case PartRole::FACE_BASE:
    case PartRole::FACE_EXTRA:
    case PartRole::BLUSH:
    case PartRole::NOSE:
    case PartRole::EYE_SCLERA:
    case PartRole::EYE_IRIS:
    case PartRole::EYE_PUPIL:
    case PartRole::EYE_HIGHLIGHT_MAIN:
    case PartRole::EYE_HIGHLIGHT_SUB:
    case PartRole::EYE_STARRY:
    case PartRole::EYE_LASHES_UPPER:
    case PartRole::EYE_LASHES_LOWER:
    case PartRole::EYE_CREASE:
    case PartRole::EYE_CLOSED:
    case PartRole::EYE_GENERIC:
    case PartRole::BROW:
    case PartRole::MOUTH_CLOSED:
    case PartRole::MOUTH_POUT:
    case PartRole::MOUTH_CAVITY:
    case PartRole::MOUTH_TEETH:
    case PartRole::MOUTH_TONGUE_OUT:
    case PartRole::MOUTH_TONGUE:
    case PartRole::MOUTH_GENERIC:
    case PartRole::HAIR_SIDE:
    case PartRole::HAIR_BANGS:
    case PartRole::AHOGE:
    case PartRole::PROP_HEAD:
    case PartRole::FALLBACK_HEAD:
      return true;
    default:
      return false;
  }
}

bool IsHead9AxisEligiblePart(const PartMeta& meta) {
  if (StartsWith(meta.id, "user_acc_")) return false;
  return IsHeadAttachedRole(ClassifyPartRole(meta).role);
}

float HashIdToPhase(std::string_view id) {
  std::string_view key = id;
  for (std::string_view suf : {"_tip_upper", "_tip_lower", "_upper", "_lower"}) {
    if (EndsWith(key, suf)) {
      key = key.substr(0, key.size() - suf.size());
      break;
    }
  }
  uint32_t h = 2166136261u;
  for (char c : key) {
    h ^= static_cast<uint8_t>(c);
    h *= 16777619u;
  }
  return static_cast<float>(h % 1000u) / 500.0f - 1.0f;
}

HairRootBand ComputeHairRootBand(const PartRect* bangs, const PartRect* back, float eyeY) {
  if (!bangs || !back) return {};
  const float top = std::max(bangs->y, back->y);
  const float bottom = std::min({bangs->y + bangs->h, back->y + back->h, eyeY});
  const float overlap =
      std::min(bangs->x + bangs->w, back->x + back->w) - std::max(bangs->x, back->x);
  if (overlap <= 0.0f || bottom <= top || !std::isfinite(bottom - top)) return {};
  const float height = bottom - top;
  return {true, bottom + height * 0.08f, bottom + height * 0.68f};
}

float ComputeHairRootWeight(const HairRootBand& band, float y, float strandV) {
  if (!band.valid || y >= band.freeFrom || strandV >= 1.0f) return 0.0f;
  const float release = (y - band.fixedUntil) / std::max(1e-5f, band.freeFrom - band.fixedUntil);
  const float t = std::max(release, (strandV - 0.8f) / 0.2f);
  if (t <= 0.0f) return 1.0f;
  if (t >= 1.0f) return 0.0f;
  return 1.0f - t * t * (3.0f - 2.0f * t);
}

float DampInwardHairSway(float raw, float sideSign, float inwardCap) {
  if (!std::isfinite(raw) || raw == 0.0f || sideSign == 0.0f || inwardCap <= 0.0f) return raw;
  const float outward = raw * sideSign;
  if (outward >= 0.0f) return raw;
  const float inward = -outward;
  return -((inwardCap * inward) / (inward + inwardCap)) * sideSign;
}

EyeGazeConfig ResolveEyeGazeConfig(
    const std::optional<EyeGazeConfig>& customEyeGaze,
    bool hasIndependentPupil) {
  if (customEyeGaze.has_value()) return *customEyeGaze;
  if (hasIndependentPupil) {
    return {4.4f, 2.4f, 3.2f, 10.4f, 6.6f, 5.4f, 9.2f, 5.8f, 5.0f, 3.2f};
  }
  return {9.5f, 6.5f, 6.5f, 9.5f, 6.5f, 6.5f, 10.0f, 6.8f, 9.0f, 6.0f};
}

float ResolveStarryEyeGazeX(
    const std::optional<EyeGazeConfig>& customEyeGaze,
    bool hasIndependentPupil) {
  if (!customEyeGaze.has_value() && !hasIndependentPupil) return 9.6f;
  return ResolveEyeGazeConfig(customEyeGaze, hasIndependentPupil).highlightMainX;
}

float ResolveStarryEyeGazeY(
    const std::optional<EyeGazeConfig>& customEyeGaze,
    bool hasIndependentPupil) {
  if (!customEyeGaze.has_value() && !hasIndependentPupil) return 6.5f;
  return ResolveEyeGazeConfig(customEyeGaze, hasIndependentPupil).highlightMainY;
}

float ResolveSideEyeGaze(float base, float diff, bool isLeftPart) {
  const float safeBase = std::isfinite(base) ? base : 0.0f;
  const float safeDiff = std::isfinite(diff) ? diff : 0.0f;
  return ClampF(isLeftPart ? (safeBase + safeDiff) : (safeBase - safeDiff), -1.0f, 1.0f);
}

float ComputeClosedEyeOpacity(float baseOpacity, float eyeClosedFactor) {
  return Clamp01(baseOpacity) * Clamp01(eyeClosedFactor);
}

float ComputeStarryEyeOpacity(
    float baseOpacity,
    float starryParam,
    float eyeClosedFactor,
    float eyeOpenVal) {
  const float closeFade = eyeOpenVal < 0.16f ? std::max(0.0f, (eyeOpenVal - 0.04f) / 0.12f) : 1.0f;
  return Clamp01(baseOpacity) * Clamp01(starryParam) *
         std::max(0.0f, 1.0f - Clamp01(eyeClosedFactor) * 1.2f) * closeFade;
}

float ComputeMouthPressOpacityScale(float mouthPress) {
  return 1.0f - Clamp01(mouthPress) * 0.35f;
}

float ComputeMouthTeethOpacityFactor(
    float mouthPucker,
    float mouthFunnel,
    float mouthPress,
    float mouthUpperUp) {
  const float pucker = Clamp01(mouthPucker);
  const float funnel = Clamp01(mouthFunnel);
  const float legacy = std::max(0.18f, 1.0f - pucker * 0.65f - funnel * 0.35f);
  const float press = Clamp01(mouthPress);
  const float upperUp = Clamp01(mouthUpperUp);
  if (press == 0.0f && upperUp == 0.0f) return legacy;
  const float revealed = std::min(1.0f, legacy + upperUp * 0.45f);
  return std::max(0.08f, revealed * (1.0f - press * 0.55f));
}

float ComputeFineMouthScaleY(
    float mouthOpen,
    float mouthFunnel,
    float mouthPucker,
    float mouthPress,
    float mouthUpperUp,
    float mouthLowerDown) {
  const float open = Clamp01(mouthOpen);
  const float funnel = Clamp01(mouthFunnel);
  const float pucker = Clamp01(mouthPucker);
  const float baseScaleY = 0.24f + open * 0.92f + funnel * 0.24f - pucker * 0.16f;
  const float press = Clamp01(mouthPress);
  const float upperUp = Clamp01(mouthUpperUp);
  const float lowerDown = Clamp01(mouthLowerDown);
  if (press == 0.0f && upperUp == 0.0f && lowerDown == 0.0f) return baseScaleY;
  return (baseScaleY + upperUp * 0.12f + lowerDown * 0.16f) * (1.0f - press * 0.28f);
}

float ComputeFineMouthCavityDeltaY(
    float u,
    float v,
    float mouthShrug,
    float mouthUpperUp,
    float mouthLowerDown) {
  const float shrug = Clamp01(mouthShrug);
  const float upperUp = Clamp01(mouthUpperUp);
  const float lowerDown = Clamp01(mouthLowerDown);
  if (shrug == 0.0f && upperUp == 0.0f && lowerDown == 0.0f) return 0.0f;
  const float centerDome = EvalBezierPath1D(u, 0.15f, 1.0f, 1.0f, 0.15f);
  return -upperUp * 4.6f * centerDome * (1.0f - v) +
         lowerDown * 5.0f * centerDome * v -
         shrug * 3.2f * (0.4f + 0.6f * centerDome);
}

void ComputeNoseSneerLocal(
    float x,
    float y,
    float boxCx,
    float boxCy,
    float noseSneer,
    float& outX,
    float& outY) {
  const float sneer = Clamp01(noseSneer);
  if (sneer <= 0.0f) {
    outX = x;
    outY = y;
    return;
  }
  outX = boxCx + (x - boxCx) * (1.0f + sneer * 0.10f);
  outY = boxCy + (y - boxCy) * (1.0f - sneer * 0.18f) - sneer * 3.2f;
}

float ComputeNoseSneerTipLiftY(float noseSneer) {
  const float sneer = Clamp01(noseSneer);
  return sneer <= 0.0f ? 0.0f : -sneer * 3.2f;
}

float ComputeTongueMouthOpenFloor(float tongueOut, float minOpen) {
  if (!std::isfinite(tongueOut) || tongueOut <= 0.001f) return 0.0f;
  return SmoothStep01(0.02f, 0.20f, Clamp01(tongueOut)) * minOpen;
}

float ComputeTonguePoutDamping(float tongueOut) {
  if (!std::isfinite(tongueOut) || tongueOut <= 0.001f) return 1.0f;
  return 1.0f - SmoothStep01(0.06f, 0.32f, Clamp01(tongueOut));
}

float ComputeTongueOutPartOpacity(float baseOpacity, float tongueOut, float openAlpha) {
  const float base = Clamp01(baseOpacity);
  const float t = Clamp01(tongueOut);
  const float open = Clamp01(openAlpha);
  if (base <= 0.0f || t <= 0.08f || open <= 0.0f) return 0.0f;
  return base * SmoothStep01(0.08f, 0.28f, t) * open;
}

float ComputeInnerTongueOpacity(
    float baseOpacity,
    float openAlpha,
    float poutBlend,
    float tongueOut,
    bool hasDedicatedTongueOut,
    bool isClipped,
    bool hasOverLipFallback) {
  const float base = Clamp01(baseOpacity);
  const float open = Clamp01(openAlpha);
  const float pout = Clamp01(poutBlend);
  const float normalOpacity = base * open * (1.0f - pout);
  const float t = Clamp01(tongueOut);
  if (t <= 0.001f) return normalOpacity;
  if (hasDedicatedTongueOut) {
    return normalOpacity * (1.0f - SmoothStep01(0.12f, 0.38f, t));
  }
  if (!isClipped && hasOverLipFallback) {
    return normalOpacity * (1.0f - SmoothStep01(0.08f, 0.28f, t));
  }
  return base * open * std::max(1.0f - pout, SmoothStep01(0.08f, 0.28f, t));
}

float ComputeTongueFallbackPassOpacity(float baseOpacity, float tongueOut, float openAlpha) {
  const float base = Clamp01(baseOpacity);
  const float t = Clamp01(tongueOut);
  const float open = Clamp01(openAlpha);
  if (base <= 0.0f || t <= 0.08f || open <= 0.0f) return 0.0f;
  return base * SmoothStep01(0.08f, 0.28f, t) * open;
}

void ApplyTongueProtrusionDelta(
    float x,
    float y,
    float v,
    const PartRect& bounds,
    float mouthShiftX,
    float mouthX,
    float tongueOut,
    float& outX,
    float& outY) {
  const float t = Clamp01(tongueOut);
  if (t <= 0.0f) {
    outX = x;
    outY = y;
    return;
  }
  const float centerX = bounds.x + bounds.w * 0.5f + mouthShiftX;
  const float vc = Clamp01(v);
  const float vPow = std::pow(vc, 1.35f);
  const float taper = 1.0f - t * (0.14f + 0.16f * vPow);
  const float tipSwayX = mouthX * 4.5f * t * vPow;
  const float rootDropY = t * bounds.h * 0.12f * (1.0f - vc);
  const float droopY = t * (bounds.h * 0.52f + 8.0f) * vPow;
  outX = centerX + (x - centerX) * taper + tipSwayX;
  outY = y + rootDropY + droopY;
}

void DeformTongueVertex(
    float x,
    float y,
    float u,
    float v,
    const PartRect& bounds,
    float mouthScaleX,
    float mouthShiftX,
    float mouthOpen,
    float mouthPucker,
    float mouthX,
    float tongueOut,
    bool isDedicatedOut,
    float& outX,
    float& outY) {
  const float boxCx = bounds.x + bounds.w * 0.5f;
  const float t = Clamp01(tongueOut);
  if (isDedicatedOut) {
    const float topY = bounds.y + bounds.h * 0.12f;
    const float vc = Clamp01(v);
    const float scaleX = std::max(0.55f, mouthScaleX * 0.96f) * (0.76f + t * 0.24f);
    const float scaleY = 0.32f + t * 0.72f;
    const float swayX = mouthX * 4.5f * t * vc * vc;
    outX = boxCx + (x - boxCx) * scaleX + mouthShiftX * 0.96f + swayX;
    outY = topY + (y - topY) * scaleY + t * 3.0f * vc - mouthX * (u - 0.5f) * 2.4f;
    return;
  }
  const float topY = bounds.y + bounds.h * 0.15f;
  const float baseScaleX = std::max(0.5f, mouthScaleX * 0.95f);
  const float baseY =
      topY + (y - topY) * (0.38f + mouthOpen * 0.8f) +
      mouthOpen * 3.2f + mouthPucker * 2.2f - mouthX * (u - 0.5f) * 3.6f;
  if (t <= 0.0f) {
    outX = boxCx + (x - boxCx) * baseScaleX + mouthShiftX * 0.96f;
    outY = baseY;
    return;
  }
  const float vc = Clamp01(v);
  const float vPow = std::pow(vc, 1.35f);
  const float widthScale = baseScaleX * (1.0f - t * (0.14f + 0.16f * vPow));
  const float tipSwayX = mouthX * 4.5f * t * vPow;
  const float rootDropY = t * bounds.h * 0.12f * (1.0f - vc);
  const float droopY = t * (bounds.h * 0.52f + 8.0f) * vPow;
  outX = boxCx + (x - boxCx) * widthScale + mouthShiftX * 0.96f + tipSwayX;
  outY = baseY + rootDropY + droopY;
}

MouthBendEdges ComputeMouthEdgesFromAlpha(
    const AlphaMap& cavityAlpha,
    const PartRect& cavityBounds,
    const AlphaMap* closedAlpha,
    const PartRect* closedBounds) {
  MouthBendEdges res;
  if (!cavityAlpha.valid() || cavityAlpha.w < 2 || cavityAlpha.h < 2 ||
      cavityBounds.w <= 0.0f || cavityBounds.h <= 0.0f) {
    return res;
  }
  const int w = cavityAlpha.w;
  const int h = cavityAlpha.h;
  const auto& data = cavityAlpha.data;

  std::vector<float> topPx(static_cast<size_t>(w), std::numeric_limits<float>::quiet_NaN());
  std::vector<float> botPx(static_cast<size_t>(w), std::numeric_limits<float>::quiet_NaN());
  std::vector<uint8_t> colMax(static_cast<size_t>(w), 0);
  int i0 = -1;
  int i1 = -1;

  for (int i = 0; i < w; ++i) {
    uint8_t maxA = 0;
    for (int j = 0; j < h; ++j) {
      maxA = std::max(maxA, data[static_cast<size_t>(j * w + i)]);
    }
    colMax[static_cast<size_t>(i)] = maxA;
    if (maxA <= 127) continue;
    for (int j = 0; j < h; ++j) {
      const float a1 = static_cast<float>(data[static_cast<size_t>(j * w + i)]);
      if (a1 > 127.0f) {
        const float a0 = j > 0 ? static_cast<float>(data[static_cast<size_t>((j - 1) * w + i)]) : 0.0f;
        topPx[static_cast<size_t>(i)] = static_cast<float>(j) + 0.5f - (a1 - 127.5f) / std::max(1.0f, a1 - a0);
        if (i0 < 0) i0 = i;
        i1 = i;
        break;
      }
    }
    for (int j = h - 1; j >= 0; --j) {
      const float a0 = static_cast<float>(data[static_cast<size_t>(j * w + i)]);
      if (a0 > 127.0f) {
        const float a1 = j + 1 < h ? static_cast<float>(data[static_cast<size_t>((j + 1) * w + i)]) : 0.0f;
        botPx[static_cast<size_t>(i)] = static_cast<float>(j) + 0.5f + (a0 - 127.5f) / std::max(1.0f, a0 - a1);
        break;
      }
    }
  }
  if (i0 < 0 || i1 <= i0) return res;

  for (int i = i0 + 1; i < i1; ++i) {
    if (std::isnan(topPx[static_cast<size_t>(i)])) topPx[static_cast<size_t>(i)] = topPx[static_cast<size_t>(i - 1)];
    if (std::isnan(botPx[static_cast<size_t>(i)])) botPx[static_cast<size_t>(i)] = botPx[static_cast<size_t>(i - 1)];
  }
  auto smoothInterior = [&](std::vector<float>& ys) {
    if (i1 - i0 < 3) return;
    std::vector<float> copy = ys;
    for (int i = i0 + 1; i < i1; ++i) {
      ys[static_cast<size_t>(i)] = 0.25f * copy[static_cast<size_t>(i - 1)] +
                                   0.50f * copy[static_cast<size_t>(i)] +
                                   0.25f * copy[static_cast<size_t>(i + 1)];
    }
  };
  smoothInterior(topPx);
  smoothInterior(botPx);

  const float scaleX = cavityBounds.w / static_cast<float>(w);
  const float scaleY = cavityBounds.h / static_cast<float>(h);
  res.top.resize(static_cast<size_t>(w));
  res.bot.resize(static_cast<size_t>(w));
  for (int i = i0; i <= i1; ++i) {
    res.top[static_cast<size_t>(i)] = cavityBounds.y + topPx[static_cast<size_t>(i)] * scaleY;
    res.bot[static_cast<size_t>(i)] = cavityBounds.y + botPx[static_cast<size_t>(i)] * scaleY;
  }

  const float leftPrev = i0 > 0 ? static_cast<float>(colMax[static_cast<size_t>(i0 - 1)]) : 0.0f;
  const float leftCur = static_cast<float>(colMax[static_cast<size_t>(i0)]);
  const float leftFrac = static_cast<float>(i0) + 0.5f - (leftCur - 127.5f) / std::max(1.0f, leftCur - leftPrev);
  const float rightNext = i1 + 1 < w ? static_cast<float>(colMax[static_cast<size_t>(i1 + 1)]) : 0.0f;
  const float rightCur = static_cast<float>(colMax[static_cast<size_t>(i1)]);
  const float rightFrac = static_cast<float>(i1) + 0.5f + (rightCur - 127.5f) / std::max(1.0f, rightCur - rightNext);
  const float xLeft = cavityBounds.x + leftFrac * scaleX;
  const float xRight = cavityBounds.x + rightFrac * scaleX;
  const float cx = (xLeft + xRight) * 0.5f;
  const float hw = std::max(1.0f, (xRight - xLeft) * 0.5f);

  const int iMid = (i0 + i1) >> 1;
  const float tM = res.top[static_cast<size_t>(iMid)];
  const float bM = res.bot[static_cast<size_t>(iMid)];
  const float tC = (res.top[static_cast<size_t>(i0)] + res.top[static_cast<size_t>(i1)]) * 0.5f;
  const float bC = (res.bot[static_cast<size_t>(i0)] + res.bot[static_cast<size_t>(i1)]) * 0.5f;
  const float dTop = std::max(0.0f, tC - tM);
  const float dBot = std::max(0.0f, bM - bC);
  float seamY =
      (dTop + dBot > 0.25f)
          ? tM + ClampF(dTop / (dTop + dBot), 0.15f, 0.85f) * (bM - tM)
          : ((res.top[static_cast<size_t>(i0)] + res.bot[static_cast<size_t>(i0)]) * 0.5f +
             (res.top[static_cast<size_t>(i1)] + res.bot[static_cast<size_t>(i1)]) * 0.5f) * 0.5f;

  float closedCenterY = seamY;
  if (closedAlpha && closedAlpha->valid() && closedBounds) {
    const int cw = closedAlpha->w;
    const int ch = closedAlpha->h;
    const float cScaleX = closedBounds->w / static_cast<float>(cw);
    const float cScaleY = closedBounds->h / static_cast<float>(ch);
    float sumY = 0.0f;
    float sumW = 0.0f;
    for (int i = 0; i < cw; ++i) {
      const float px = closedBounds->x + (static_cast<float>(i) + 0.5f) * cScaleX;
      if (std::fabs(px - cx) > hw * 0.45f) continue;
      for (int j = 0; j < ch; ++j) {
        const uint8_t a = closedAlpha->data[static_cast<size_t>(j * cw + i)];
        if (a > 16) {
          sumY += (closedBounds->y + (static_cast<float>(j) + 0.5f) * cScaleY) * static_cast<float>(a);
          sumW += static_cast<float>(a);
        }
      }
    }
    if (sumW > 0.0f) {
      closedCenterY = sumY / sumW;
      if (closedCenterY > tM && closedCenterY < bM) {
        seamY = closedCenterY;
      }
    }
  }

  for (int i = 0; i < i0; ++i) {
    res.top[static_cast<size_t>(i)] = seamY;
    res.bot[static_cast<size_t>(i)] = seamY;
  }
  for (int i = i1 + 1; i < w; ++i) {
    res.top[static_cast<size_t>(i)] = seamY;
    res.bot[static_cast<size_t>(i)] = seamY;
  }

  res.valid = true;
  res.bounds = cavityBounds;
  res.w = w;
  res.i0 = i0;
  res.i1 = i1;
  res.xLeft = xLeft;
  res.xRight = xRight;
  res.cx = cx;
  res.hw = hw;
  res.seamY = seamY;
  res.closedCenterY = closedCenterY;
  return res;
}

void ComputeMouthBendKinematics(
    float mouthOpen,
    float mouthForm,
    float mouthFunnel,
    float mouthPucker,
    float mouthX,
    float mouthPress,
    float mouthShrug,
    float mouthUpperUp,
    float mouthLowerDown,
    MouthBendKinematics& out) {
  const float open = Clamp01(mouthOpen);
  const float form = ClampF(mouthForm, -1.0f, 1.0f);
  const float funnel = Clamp01(mouthFunnel);
  const float pucker = Clamp01(mouthPucker);
  const float mx = ClampF(mouthX, -1.0f, 1.0f);
  const float press = Clamp01(mouthPress);
  const float shrug = Clamp01(mouthShrug);
  const float upperUp = Clamp01(mouthUpperUp);
  const float lowerDown = Clamp01(mouthLowerDown);

  const float roundness = std::max(funnel, pucker);
  const float scaleX = std::max(
      0.48f,
      0.94f + form * 0.18f - funnel * 0.26f - pucker * 0.30f -
          press * 0.12f - shrug * 0.08f + upperUp * 0.06f + lowerDown * 0.05f);

  const float openAct = SmoothStep01(0.0f, 0.18f, open);
  const float openCurve = open <= 0.0f ? 0.0f : std::pow(open, 0.92f);
  const float sadArch = std::max(0.0f, -form);
  const float smileOpenLift = std::max(0.0f, form) * 0.12f;
  const float roundBoost = std::max(funnel, pucker * 0.75f);
  const float pressDamp = 1.0f - press * 0.35f;

  out.scaleX = scaleX;
  out.sTop = open <= 0.0f
                 ? 0.0f
                 : std::min(1.02f, (openCurve * (0.20f + smileOpenLift + roundBoost * 0.60f + sadArch * 0.30f) +
                                    upperUp * 0.22f * openAct) * pressDamp);
  out.sBot = open <= 0.0f
                 ? 0.0f
                 : std::max(0.0f, (openCurve * (0.96f - funnel * 0.06f - pucker * 0.22f - sadArch * 0.12f) +
                                   lowerDown * 0.22f * openAct) * pressDamp);
  out.open = open;
  out.openAlpha = SmoothStep01(0.005f, 0.035f, open);
  out.lowerLipAlpha = SmoothStep01(0.04f, 0.16f, open);
  out.form = form;
  out.roundness = roundness;
  out.press = press;
  out.pressScale = std::max(0.3f, 1.0f - press * 0.40f);
  out.shrug = shrug;
  out.mouthX = mx;
  out.shiftX = mx * 7.5f;
}

float ComputeMouthBendSeamDy(float u, const MouthBendKinematics& k) {
  const float uc = Clamp01(u);
  const float s = uc * 2.0f - 1.0f;
  const float cornerS2 = s * s;
  const float cornerDamp = 1.0f - k.roundness * 0.55f;
  const float centerArch = EvalBezierPath1D(uc, -0.35f, 1.0f, 1.0f, -0.35f);
  const float smileOpenFlatten = 1.0f - SmoothStep01(0.05f, 0.42f, k.open) * 0.54f;
  const float cornerLift =
      k.form >= 0.0f
          ? (k.form * 2.4f + 0.55f * (1.0f - k.roundness)) * smileOpenFlatten
          : k.form * 3.4f + 0.55f * (1.0f - k.roundness) * (1.0f - std::min(1.0f, -k.form * 1.5f));
  return -cornerLift * cornerS2 * cornerDamp * (1.0f - k.press * 0.35f) -
         k.mouthX * (uc - 0.5f) * 4.8f -
         k.shrug * 3.6f * centerArch;
}

float SampleMouthEdgeY(const MouthBendEdges& edges, float x, bool bottom) {
  if (x <= edges.xLeft || x >= edges.xRight) return edges.seamY;
  const auto& ys = bottom ? edges.bot : edges.top;
  const float xI0 = edges.bounds.x + ((static_cast<float>(edges.i0) + 0.5f) / static_cast<float>(edges.w)) * edges.bounds.w;
  const float xI1 = edges.bounds.x + ((static_cast<float>(edges.i1) + 0.5f) / static_cast<float>(edges.w)) * edges.bounds.w;
  if (x <= xI0) {
    const float t = Clamp01((x - edges.xLeft) / std::max(1e-4f, xI0 - edges.xLeft));
    return edges.seamY + (ys[static_cast<size_t>(edges.i0)] - edges.seamY) * t;
  }
  if (x >= xI1) {
    const float t = Clamp01((edges.xRight - x) / std::max(1e-4f, edges.xRight - xI1));
    return edges.seamY + (ys[static_cast<size_t>(edges.i1)] - edges.seamY) * t;
  }
  const float f = ((x - edges.bounds.x) / edges.bounds.w) * static_cast<float>(edges.w) - 0.5f;
  const int k = std::max(edges.i0, std::min(edges.i1 - 1, static_cast<int>(std::floor(f))));
  const float t = Clamp01(f - static_cast<float>(k));
  return ys[static_cast<size_t>(k)] * (1.0f - t) + ys[static_cast<size_t>(k + 1)] * t;
}

static float ComputeMouthBendTongueScaleX(
    float mouthScaleX,
    float tongueOut,
    float mouthHalfW,
    float tongueHalfW) {
  const float t = Clamp01(tongueOut);
  const float clampedMouth = ClampF(mouthScaleX, 0.45f, 1.15f);
  const float natural = (0.96f + (clampedMouth - 0.85f) * 0.16f) * (0.90f + t * 0.12f);
  if (mouthHalfW > 0.0f && tongueHalfW > 0.0f) {
    const float fitCap = (mouthHalfW * clampedMouth * 0.88f) / tongueHalfW;
    const float k = 0.09f;
    const float h = std::max(0.0f, k - std::fabs(natural - fitCap)) / k;
    return std::min(natural, fitCap) - h * h * k * 0.25f;
  }
  return natural;
}

void DeformMouthBendTongueOut(
    float x,
    float y,
    float v,
    const MouthBendEdges& edges,
    const MouthBendKinematics& k,
    float tongueOut,
    const PartRect* tongueBounds,
    float& outX,
    float& outY) {
  const float t = Clamp01(tongueOut);
  const float vc = Clamp01(v);
  const float tongueHalfW = tongueBounds ? std::max(2.0f, (tongueBounds->w - 4.0f) * 0.5f) : 0.0f;
  const float baseScaleX = ComputeMouthBendTongueScaleX(k.scaleX, t, edges.hw, tongueHalfW);
  const float rootPinch = 1.0f - (1.0f - SmoothStep01(0.0f, 0.42f, vc)) * 0.10f;
  const float tScaleX = baseScaleX * rootPinch;
  const float tScaleY = 0.42f + t * 0.66f;
  const float seamDyCenter = ComputeMouthBendSeamDy(0.5f, k);
  const float topAnchorRest = edges.seamY + 0.3f;
  const float topAnchorLive = edges.seamY + seamDyCenter + k.sBot * 1.2f;
  const float swayX = k.mouthX * 2.8f * t * vc * vc;
  outX = edges.cx + (x - edges.cx) * tScaleX + k.shiftX * 0.96f + swayX;
  outY = topAnchorLive + (y - topAnchorRest) * tScaleY;
}

void DeformMouthBendFallbackTongue(
    float x,
    float y,
    float v,
    const PartRect& bounds,
    const MouthBendEdges& edges,
    const MouthBendKinematics& k,
    float tongueOut,
    float& outX,
    float& outY) {
  const float t = Clamp01(tongueOut);
  const float vc = Clamp01(v);
  const float vPow = std::pow(vc, 1.35f);
  const float uM = Clamp01(0.5f + ((x - edges.cx) / edges.hw) * 0.5f);
  const float seamDy = ComputeMouthBendSeamDy(uM, k);
  const float dyFromSeam = y - edges.seamY;
  const float baseY = edges.seamY + dyFromSeam * (dyFromSeam < 0.0f ? k.sTop : k.sBot) + seamDy;
  const float stableScaleX =
      t <= 0.0f ? k.scaleX
                : k.scaleX + (ComputeMouthBendTongueScaleX(k.scaleX, t, 0.0f, 0.0f) - k.scaleX) *
                                 SmoothStep01(0.05f, 0.35f, t);
  const float swayX = k.mouthX * 3.0f * t * vPow;
  const float droopY = t * (bounds.h * 0.32f + 3.2f) * vPow;
  outX = edges.cx + (x - edges.cx) * stableScaleX + k.shiftX + swayX;
  outY = baseY + droopY;
}

std::vector<float> InsertAxisBreak(
    const std::vector<float>* existing,
    int baseCount,
    float vTarget,
    float eps) {
  std::vector<float> arr;
  if (existing && !existing->empty()) {
    arr = *existing;
  } else {
    arr.resize(static_cast<size_t>(baseCount + 1));
    for (int i = 0; i <= baseCount; ++i) {
      arr[static_cast<size_t>(i)] = static_cast<float>(i) / static_cast<float>(baseCount);
    }
  }
  if (!(vTarget > eps && vTarget < 1.0f - eps)) return arr;
  for (float& val : arr) {
    if (std::fabs(val - vTarget) <= eps) {
      val = vTarget;
      return arr;
    }
  }
  arr.push_back(vTarget);
  std::sort(arr.begin(), arr.end());
  return arr;
}

bool InterpolateHead9AxisGrid(
    const Head9AxisGridSet& gridSet,
    float axNorm,
    float ayNorm,
    std::array<float, 16>& outDx,
    std::array<float, 16>& outDy) {
  static constexpr std::array<float, 16> kZero{};
  const float ax = ClampF(axNorm, -1.0f, 1.0f);
  const float ay = ClampF(ayNorm, -1.0f, 1.0f);
  const float tx = std::fabs(ax);
  const float ty = std::fabs(ay);

  const auto* g0 = gridSet.center.present ? &gridSet.center : nullptr;
  const auto* gx = (ax < 0.0f ? (gridSet.left.present ? &gridSet.left : nullptr)
                              : (gridSet.right.present ? &gridSet.right : nullptr));
  const auto* gy = (ay < 0.0f ? (gridSet.down.present ? &gridSet.down : nullptr)
                              : (gridSet.up.present ? &gridSet.up : nullptr));
  const Head9AxisGridPose* gxy = nullptr;
  if (ax < 0.0f) {
    gxy = ay < 0.0f ? (gridSet.downLeft.present ? &gridSet.downLeft : nullptr)
                    : (gridSet.upLeft.present ? &gridSet.upLeft : nullptr);
  } else {
    gxy = ay < 0.0f ? (gridSet.downRight.present ? &gridSet.downRight : nullptr)
                    : (gridSet.upRight.present ? &gridSet.upRight : nullptr);
  }

  if (!g0 && !gx && !gy && !gxy) {
    outDx.fill(0.0f);
    outDy.fill(0.0f);
    return false;
  }

  const auto& g0Dx = g0 ? g0->dx : kZero;
  const auto& g0Dy = g0 ? g0->dy : kZero;
  const auto& gxDx = gx ? gx->dx : kZero;
  const auto& gxDy = gx ? gx->dy : kZero;
  const auto& gyDx = gy ? gy->dx : kZero;
  const auto& gyDy = gy ? gy->dy : kZero;

  bool nonZero = false;
  if (gxy) {
    const float w00 = (1.0f - tx) * (1.0f - ty);
    const float w10 = tx * (1.0f - ty);
    const float w01 = (1.0f - tx) * ty;
    const float w11 = tx * ty;
    for (size_t i = 0; i < 16; ++i) {
      const float dx = g0Dx[i] * w00 + gxDx[i] * w10 + gyDx[i] * w01 + gxy->dx[i] * w11;
      const float dy = g0Dy[i] * w00 + gxDy[i] * w10 + gyDy[i] * w01 + gxy->dy[i] * w11;
      outDx[i] = dx;
      outDy[i] = dy;
      if (!nonZero && (std::fabs(dx) > 1e-5f || std::fabs(dy) > 1e-5f)) nonZero = true;
    }
  } else {
    const float w0 = 1.0f - tx - ty;
    for (size_t i = 0; i < 16; ++i) {
      const float dx = g0Dx[i] * w0 + gxDx[i] * tx + gyDx[i] * ty;
      const float dy = g0Dy[i] * w0 + gxDy[i] * tx + gyDy[i] * ty;
      outDx[i] = dx;
      outDy[i] = dy;
      if (!nonZero && (std::fabs(dx) > 1e-5f || std::fabs(dy) > 1e-5f)) nonZero = true;
    }
  }
  return nonZero;
}

static float EvalAxisOpacity(const AngleOpacityAxisRule& rule, float angleDeg) {
  float factor = 1.0f;
  if (rule.fadeInStart.has_value() && rule.fadeInEnd.has_value()) {
    factor *= SmoothStep01(*rule.fadeInStart, *rule.fadeInEnd, angleDeg);
  }
  if (rule.fadeOutStart.has_value() && rule.fadeOutEnd.has_value()) {
    factor *= 1.0f - SmoothStep01(*rule.fadeOutStart, *rule.fadeOutEnd, angleDeg);
  }
  return Clamp01(rule.minOpacity + (rule.maxOpacity - rule.minOpacity) * factor);
}

float EvaluateAngleOpacity(
    const PartAngleOpacity& rule,
    float angleXDeg,
    float angleYDeg,
    bool active9Axis) {
  const float sx = active9Axis && std::isfinite(angleXDeg) ? angleXDeg : 0.0f;
  const float sy = active9Axis && std::isfinite(angleYDeg) ? angleYDeg : 0.0f;
  float mult = 1.0f;
  if (rule.x.has_value()) mult *= EvalAxisOpacity(*rule.x, sx);
  if (rule.y.has_value()) mult *= EvalAxisOpacity(*rule.y, sy);
  return Clamp01(mult);
}

float ComputeEffectivePartZIndex(
    float baseZIndex,
    const std::optional<PartZShiftByAngleX>& zShift,
    float angleXDeg,
    bool active9Axis) {
  if (!active9Axis || !zShift.has_value()) return baseZIndex;
  const float sx = std::isfinite(angleXDeg) ? angleXDeg : 0.0f;
  if (zShift->threshold <= 0.0f) {
    if (sx < 0.0f) return baseZIndex + zShift->neg;
    if (sx > 0.0f) return baseZIndex + zShift->pos;
    return baseZIndex;
  }
  if (sx <= -zShift->threshold) return baseZIndex + zShift->neg;
  if (sx >= zShift->threshold) return baseZIndex + zShift->pos;
  return baseZIndex;
}

void PrepareBody6DofFrame(
    Body6DofFrame& out,
    float posX,
    float posY,
    float posZ,
    float canvasW,
    float canvasH,
    float bodyPivotX,
    float bodyPivotY,
    float neckBaseY,
    float upperSpan) {
  const float px = ClampF(posX, -1.0f, 1.0f);
  const float py = ClampF(posY, -1.0f, 1.0f);
  const float pz = ClampF(posZ, -1.0f, 1.0f);
  out.posX = px;
  out.posY = py;
  out.posZ = pz;
  out.active = std::fabs(px) > 1e-5f || std::fabs(py) > 1e-5f || std::fabs(pz) > 1e-5f;
  out.canvasW = canvasW > 1.0f ? canvasW : 1.0f;
  out.canvasH = canvasH > 1.0f ? canvasH : 1.0f;
  out.pivotX = bodyPivotX;
  out.pivotY = bodyPivotY;
  out.upperSpan = upperSpan > 1.0f ? upperSpan : 1.0f;
  out.focusY = neckBaseY + out.upperSpan * 0.12f;
}

float ProjectBody6DofPoint(
    const Body6DofFrame& frame,
    float x,
    float y,
    float& outX,
    float& outY,
    float weight) {
  const float w = Clamp01(weight);
  if (!frame.active || w == 0.0f) {
    outX = x;
    outY = y;
    return 1.0f;
  }
  const float px = frame.posX * w;
  const float py = frame.posY * w;
  const float pz = frame.posZ * w;
  const float t = Clamp01((frame.pivotY - y) / (frame.upperSpan * 1.15f));
  const float s = t * t * (3.0f - 2.0f * t);
  const float scaleX = 1.0f + pz * (0.055f + 0.085f * s);
  const float scaleY = 1.0f + pz * (0.055f + 0.075f * s);
  const float dx = px * frame.canvasW * (0.032f + 0.058f * s);
  const float vertRef = std::min(frame.canvasH, frame.upperSpan * 2.2f);
  const float dyPos = (py >= 0.0f ? -py * 0.042f : -py * 0.068f) * vertRef * (0.45f + 0.55f * s);
  const float dyLean = pz * 0.022f * vertRef * s;
  outX = frame.pivotX + (x - frame.pivotX) * scaleX + dx;
  outY = frame.focusY + (y - frame.focusY) * scaleY + dyPos + dyLean;
  return (scaleX + scaleY) * 0.5f;
}

std::vector<float> GripAxisBreaks(
    const std::vector<float>* breaks,
    int count,
    float start,
    float length,
    float pivot,
    float grip) {
  std::vector<float> pts;
  if (breaks && !breaks->empty()) {
    pts = *breaks;
  } else {
    pts.resize(static_cast<size_t>(count + 1));
    for (int i = 0; i <= count; ++i) {
      pts[static_cast<size_t>(i)] = static_cast<float>(i) / static_cast<float>(count);
    }
  }
  const float invLen = 1.0f / std::max(1e-6f, length);
  pts.push_back(Clamp01((pivot - start) * invLen));
  pts.push_back(Clamp01((grip - start) * invLen));
  std::sort(pts.begin(), pts.end());
  pts.erase(std::unique(pts.begin(), pts.end(), [](float a, float b) { return std::fabs(a - b) < 1e-6f; }), pts.end());
  return pts;
}

static void LocateAxis(float t, int n, const std::vector<float>& breaks, int& outIdx, float& outFrac) {
  if (breaks.empty()) {
    const float s = t * static_cast<float>(n);
    const int i = std::clamp(static_cast<int>(std::floor(s)), 0, n - 1);
    outIdx = i;
    outFrac = s - static_cast<float>(i);
    return;
  }
  int i = 0;
  while (i < n - 1 && breaks[static_cast<size_t>(i + 1)] < t) ++i;
  const float span = breaks[static_cast<size_t>(i + 1)] - breaks[static_cast<size_t>(i)];
  outIdx = i;
  outFrac = span > 1e-9f ? Clamp01((t - breaks[static_cast<size_t>(i)]) / span) : 0.0f;
}

void SampleGrid(const GripGridMesh& mesh, float px, float py, float& outX, float& outY) {
  if (!mesh.positions || mesh.positions->empty()) {
    outX = px;
    outY = py;
    return;
  }
  const float u = Clamp01((px - mesh.bounds.x) / std::max(1e-6f, mesh.bounds.w));
  const float v = Clamp01((py - mesh.bounds.y) / std::max(1e-6f, mesh.bounds.h));
  int c = 0, r = 0;
  float fu = 0.0f, fv = 0.0f;
  LocateAxis(u, mesh.cols, mesh.uBreaks, c, fu);
  LocateAxis(v, mesh.rows, mesh.vBreaks, r, fv);
  const int stride = mesh.cols + 1;
  const auto& p = *mesh.positions;
  const size_t i00 = static_cast<size_t>((r * stride + c) * 2);
  const size_t i10 = i00 + 2;
  const size_t i01 = i00 + static_cast<size_t>(stride * 2);
  const size_t i11 = i01 + 2;
  const float w11 = std::max(0.0f, fu + fv - 1.0f);
  const float w00 = std::max(0.0f, 1.0f - fu - fv);
  const float w10 = fu - w11;
  const float w01 = fv - w11;
  outX = p[i00] * w00 + p[i10] * w10 + p[i01] * w01 + p[i11] * w11;
  outY = p[i00 + 1] * w00 + p[i10 + 1] * w10 + p[i01 + 1] * w01 + p[i11 + 1] * w11;
}

void ApplyGripOffsetInPlace(
    std::vector<float>& deformed,
    const std::vector<float>& base,
    float rootX,
    float rootY,
    float gripX,
    float gripY,
    float dx,
    float dy) {
  if (std::fabs(dx) < 1e-4f && std::fabs(dy) < 1e-4f) return;
  const float ax = gripX - rootX;
  const float ay = gripY - rootY;
  const float len2 = ax * ax + ay * ay;
  for (size_t i = 0; i + 1 < base.size(); i += 2) {
    float w = 1.0f;
    if (len2 >= 1e-6f) {
      const float t = Clamp01(((base[i] - rootX) * ax + (base[i + 1] - rootY) * ay) / len2);
      w = t * t * (3.0f - 2.0f * t);
    }
    if (w <= 0.0f) continue;
    deformed[i] += dx * w;
    deformed[i + 1] += dy * w;
  }
}

std::vector<float> ComputeOutlineDistances(
    const AlphaMap& alpha,
    const PartRect& bounds,
    const std::vector<float>& verts) {
  const int w = alpha.w;
  const int h = alpha.h;
  const auto& data = alpha.data;
  const float sx = bounds.w / static_cast<float>(w);
  const float sy = bounds.h / static_cast<float>(h);
  auto at = [&](int i, int j) -> float {
    const int ci = std::clamp(i, 0, w - 1);
    const int cj = std::clamp(j, 0, h - 1);
    return static_cast<float>(data[static_cast<size_t>(cj * w + ci)]);
  };
  std::vector<float> pts;
  auto push = [&](float fi, float fj, int i, int j) {
    float gx = (at(i + 1, j) - at(i - 1, j)) / sx;
    float gy = (at(i, j + 1) - at(i, j - 1)) / sy;
    const float g = std::hypot(gx, gy);
    if (g < 1e-6f) return;
    gx /= g;
    gy /= g;
    pts.push_back(bounds.x + (fi + 0.5f) * sx);
    pts.push_back(bounds.y + (fj + 0.5f) * sy);
    pts.push_back(gx);
    pts.push_back(gy);
  };
  for (int j = 0; j < h; ++j) {
    for (int i = 0; i < w; ++i) {
      const float a = static_cast<float>(data[static_cast<size_t>(j * w + i)]) - 127.5f;
      if (i + 1 < w) {
        const float b = static_cast<float>(data[static_cast<size_t>(j * w + i + 1)]) - 127.5f;
        if ((a < 0.0f) != (b < 0.0f)) push(static_cast<float>(i) + a / (a - b), static_cast<float>(j), a > b ? i : i + 1, j);
      }
      if (j + 1 < h) {
        const float b = static_cast<float>(data[static_cast<size_t>((j + 1) * w + i)]) - 127.5f;
        if ((a < 0.0f) != (b < 0.0f)) push(static_cast<float>(i), static_cast<float>(j) + a / (a - b), i, a > b ? j : j + 1);
      }
    }
  }
  std::vector<float> out((verts.size() / 2) * 3, 0.0f);
  for (size_t v = 0, o = 0; v + 1 < verts.size(); v += 2, o += 3) {
    const float x = verts[v];
    const float y = verts[v + 1];
    float best = std::numeric_limits<float>::infinity();
    int k = -1;
    for (size_t q = 0; q + 3 < pts.size(); q += 4) {
      const float dx = x - pts[q];
      const float dy = y - pts[q + 1];
      const float dd = dx * dx + dy * dy;
      if (dd < best) {
        best = dd;
        k = static_cast<int>(q);
      }
    }
    if (k < 0) {
      out[o] = 1e9f;
      continue;
    }
    out[o] = (x - pts[static_cast<size_t>(k)]) * pts[static_cast<size_t>(k + 2)] +
             (y - pts[static_cast<size_t>(k + 1)]) * pts[static_cast<size_t>(k + 3)];
    out[o + 1] = pts[static_cast<size_t>(k + 2)];
    out[o + 2] = pts[static_cast<size_t>(k + 3)];
  }
  return out;
}

ExpressionFrame BuildExpressionFrame(const RigManifest& manifest) {
  ExpressionFrame f;
  if (!manifest.expressionAxes.has_value()) return f;
  const float faceRad = std::atan2(
      manifest.eyeLCenterY - manifest.eyeRCenterY,
      manifest.eyeLCenterX - manifest.eyeRCenterX);
  const float closedRad = manifest.expressionAxes->closedMouthDeg * kPi / 180.0f;
  const float openRad = manifest.expressionAxes->openMouthDeg * kPi / 180.0f;
  f.valid = true;
  f.faceCos = std::cos(faceRad);
  f.faceSin = std::sin(faceRad);
  f.closedCos = std::cos(closedRad);
  f.closedSin = std::sin(closedRad);
  f.openCos = std::cos(openRad);
  f.openSin = std::sin(openRad);
  f.mouthX = manifest.mouthCenterX;
  f.mouthY = manifest.mouthCenterY;
  f.leftX = manifest.eyeLCenterX;
  f.leftY = manifest.eyeLCenterY;
  f.rightX = manifest.eyeRCenterX;
  f.rightY = manifest.eyeRCenterY;
  return f;
}

bool IsExpressionMouthRole(PartRole role) {
  return role == PartRole::MOUTH_CAVITY || role == PartRole::MOUTH_TEETH ||
         role == PartRole::MOUTH_TONGUE || role == PartRole::MOUTH_TONGUE_OUT ||
         role == PartRole::MOUTH_CLOSED || role == PartRole::MOUTH_POUT;
}

bool IsExpressionLidRole(PartRole role, bool lashBends) {
  return role == PartRole::EYE_SCLERA || role == PartRole::EYE_CREASE ||
         (!lashBends && (role == PartRole::EYE_LASHES_LOWER || role == PartRole::EYE_LASHES_UPPER));
}

static void ScaleExpressionPoint(
    float srcCos,
    float srcSin,
    float faceCos,
    float faceSin,
    float cx,
    float cy,
    float x,
    float y,
    float scaleX,
    float scaleY,
    float offsetX,
    float offsetY,
    float& outX,
    float& outY) {
  const float dx = x - cx;
  const float dy = y - cy;
  const float u = (dx * srcCos + dy * srcSin) * scaleX + offsetX;
  const float v = (dy * srcCos - dx * srcSin) * scaleY + offsetY;
  outX = cx + u * faceCos - v * faceSin;
  outY = cy + u * faceSin + v * faceCos;
}

void DeformExpressionMouthPoint(
    const ExpressionFrame& frame,
    PartRole role,
    float x,
    float y,
    float u,
    float v,
    float boundsHeight,
    float mouthOpen,
    float mouthForm,
    float mouthFunnel,
    float mouthPucker,
    float mouthX,
    float mouthPress,
    float mouthScaleX,
    float mouthScaleY,
    float mouthShiftX,
    float tongueOut,
    bool isFallbackTongue,
    float& outX,
    float& outY) {
  if (role == PartRole::MOUTH_TONGUE_OUT) {
    const float t = Clamp01(tongueOut);
    const float vc = Clamp01(v);
    const float width = std::max(0.55f, mouthScaleX * 0.96f) * (0.76f + t * 0.24f);
    const float height = 0.32f + t * 0.72f;
    const float offsetX = mouthShiftX * 0.96f + mouthX * 4.5f * t * vc * vc;
    const float offsetY = t * 3.0f * vc - mouthX * (u - 0.5f) * 2.4f;
    ScaleExpressionPoint(frame.openCos, frame.openSin, frame.faceCos, frame.faceSin,
                         frame.mouthX, frame.mouthY, x, y, width, height, offsetX, offsetY, outX, outY);
    return;
  }
  const bool closed = role == PartRole::MOUTH_CLOSED;
  const bool pout = role == PartRole::MOUTH_POUT;
  const float press = Clamp01(mouthPress);
  const float sc = closed ? frame.closedCos : (pout ? frame.faceCos : frame.openCos);
  const float ss = closed ? frame.closedSin : (pout ? frame.faceSin : frame.openSin);
  float width = closed
                    ? std::max(0.45f, 0.92f + mouthForm * 0.22f - mouthPucker * 0.36f - press * 0.14f)
                    : (pout ? std::max(0.42f, 0.72f + mouthFunnel * 0.4f - mouthPucker * 0.2f - press * 0.14f)
                            : std::max(0.42f, mouthScaleX));
  const float height = closed ? (1.0f - press * 0.42f)
                              : (pout ? (0.52f + mouthOpen * 0.68f + mouthFunnel * 0.16f) * (1.0f - press * 0.30f)
                                      : mouthScaleY);
  const float lift = pout ? 0.0f
                          : mouthForm * EvalBezierPath1D(u, 1.0f, 0.0f, 0.0f, 1.0f) *
                                (closed ? 3.2f * (1.0f - press * 0.35f) : 2.3f);
  const float tongue = role == PartRole::MOUTH_TONGUE ? 1.3f * mouthOpen * mouthOpen : 0.0f;
  float offsetX = mouthShiftX;
  float offsetY = tongue - lift - mouthX * (u - 0.5f) * 4.8f;
  if (isFallbackTongue) {
    const float t = Clamp01(tongueOut);
    if (t > 0.0f) {
      const float vc = Clamp01(v);
      const float vPow = std::pow(vc, 1.35f);
      width *= 1.0f - t * (0.14f + 0.16f * vPow);
      offsetX += mouthX * 4.5f * t * vPow;
      offsetY += t * boundsHeight * 0.12f * (1.0f - vc) + t * (boundsHeight * 0.52f + 8.0f) * vPow;
    }
  }
  ScaleExpressionPoint(sc, ss, frame.faceCos, frame.faceSin,
                       frame.mouthX, frame.mouthY, x, y, width, height, offsetX, offsetY, outX, outY);
}

void DeformExpressionLidPoint(
    const ExpressionFrame& frame,
    PartRole role,
    bool isLeftPart,
    float x,
    float y,
    float u,
    float open,
    float smile,
    float axParallax,
    float eyeBlinkScale,
    float lashWiggle,
    float& outX,
    float& outY) {
  const float cx = isLeftPart ? frame.leftX : frame.rightX;
  const float cy = isLeftPart ? frame.leftY : frame.rightY;
  const float height = 0.05f + std::max(0.04f, open) * 0.95f;
  const float width = 1.0f - std::max(0.0f, isLeftPart ? -axParallax : axParallax) * 0.10f;
  const float drop = (1.0f - height) * 3.0f * eyeBlinkScale;
  const float wing = role == PartRole::EYE_LASHES_UPPER ? lashWiggle * (isLeftPart ? u : 1.0f - u) : 0.0f;
  ScaleExpressionPoint(frame.faceCos, frame.faceSin, frame.faceCos, frame.faceSin,
                       cx, cy, x, y, width, height, 0.0f, drop + wing - smile * 1.6f, outX, outY);
}

// ---------------------------------------------------------------------------
// SkullSurface
// ---------------------------------------------------------------------------

float SkullSurface::Smooth(float t) {
  t = Clamp01(t);
  return t * t * (3.0f - 2.0f * t);
}

void SkullSurface::AnchorAt(float px, float py, float lift) {
  anchorU_ = ((px - cx_) * c_ + (py - cy_) * s_) / size_;
  anchorV_ = (-(px - cx_) * s_ + (py - cy_) * c_) / size_ - lift;
  hasAnchor_ = true;
}

void SkullSurface::ClearAnchor() {
  hasAnchor_ = false;
}

FaceProfile SkullSurface::BuildProfile(const AlphaMap& a, const PartRect& b) const {
  FaceProfile prof;
  if (!active || !a.valid() || b.w <= 0.0f || b.h <= 0.0f) return prof;
  const float corners[4][2] = {
      {b.x, b.y}, {b.x + b.w, b.y}, {b.x, b.y + b.h}, {b.x + b.w, b.y + b.h}};
  float uMin = std::numeric_limits<float>::infinity();
  float uMax = -std::numeric_limits<float>::infinity();
  float vMin = std::numeric_limits<float>::infinity();
  float vMax = -std::numeric_limits<float>::infinity();
  for (const auto& pt : corners) {
    const float u = ((pt[0] - cx_) * c_ + (pt[1] - cy_) * s_) / size_;
    const float v = (-(pt[0] - cx_) * s_ + (pt[1] - cy_) * c_) / size_;
    uMin = std::min(uMin, u);
    uMax = std::max(uMax, u);
    vMin = std::min(vMin, v);
    vMax = std::max(vMax, v);
  }
  const float step = 0.02f;
  const float du = 0.008f;
  const int n = static_cast<int>(std::ceil((vMax - vMin) / step)) + 1;
  if (n <= 0) return prof;
  const float qNaN = std::numeric_limits<float>::quiet_NaN();
  std::vector<float> L(static_cast<size_t>(n), qNaN);
  std::vector<float> R(static_cast<size_t>(n), qNaN);
  for (int i = 0; i < n; ++i) {
    const float v = vMin + static_cast<float>(i) * step;
    for (float u = uMin; u <= uMax; u += du) {
      const float pxW = cx_ + (u * c_ - v * s_) * size_;
      const float pyW = cy_ + (u * s_ + v * c_) * size_;
      const int ix = static_cast<int>(std::floor((pxW - b.x) / b.w * static_cast<float>(a.w)));
      const int iy = static_cast<int>(std::floor((pyW - b.y) / b.h * static_cast<float>(a.h)));
      if (ix < 0 || iy < 0 || ix >= a.w || iy >= a.h ||
          a.data[static_cast<size_t>(iy * a.w + ix)] < 128) {
        continue;
      }
      if (std::isnan(L[static_cast<size_t>(i)])) L[static_cast<size_t>(i)] = u;
      R[static_cast<size_t>(i)] = u;
    }
  }
  int first = -1, last = -1;
  for (int i = 0; i < n; ++i) {
    if (!std::isnan(L[static_cast<size_t>(i)])) {
      if (first < 0) first = i;
      last = i;
    }
  }
  if (first < 0 || last - first < 10) return prof;
  const int m = last - first + 1;
  prof.L.resize(static_cast<size_t>(m));
  prof.R.resize(static_cast<size_t>(m));
  float width = 0.0f;
  float left = std::numeric_limits<float>::infinity();
  float right = -std::numeric_limits<float>::infinity();
  for (int i = 0; i < m; ++i) {
    const int k = first + i;
    prof.L[static_cast<size_t>(i)] =
        std::isnan(L[static_cast<size_t>(k)]) ? prof.L[static_cast<size_t>(i - 1)] : L[static_cast<size_t>(k)];
    prof.R[static_cast<size_t>(i)] =
        std::isnan(R[static_cast<size_t>(k)]) ? prof.R[static_cast<size_t>(i - 1)] : R[static_cast<size_t>(k)];
    width = std::max(width, prof.R[static_cast<size_t>(i)] - prof.L[static_cast<size_t>(i)]);
    left = std::min(left, prof.L[static_cast<size_t>(i)]);
    right = std::max(right, prof.R[static_cast<size_t>(i)]);
  }
  prof.valid = true;
  prof.v0 = vMin + static_cast<float>(first) * step;
  prof.step = step;
  prof.top = prof.v0;
  prof.bot = prof.v0 + static_cast<float>(m - 1) * step;
  prof.width = width;
  prof.left = left;
  prof.right = right;
  return prof;
}

void SkullSurface::EdgesAt(float v, float& outL, float& outR) const {
  const auto& p = *profile;
  const float maxIdx = static_cast<float>(p.L.size() - 1);
  const float t = ClampF((v - p.v0) / p.step, 0.0f, maxIdx);
  const int i = std::min(static_cast<int>(p.L.size()) - 2, static_cast<int>(std::floor(t)));
  const float f = t - static_cast<float>(i);
  outL = p.L[static_cast<size_t>(i)] + (p.L[static_cast<size_t>(i + 1)] - p.L[static_cast<size_t>(i)]) * f;
  outR = p.R[static_cast<size_t>(i)] + (p.R[static_cast<size_t>(i + 1)] - p.R[static_cast<size_t>(i)]) * f;
}

void SkullSurface::Prepare(
    const RigManifest& m,
    float span,
    float yaw,
    float pitch,
    float turnRad,
    float turnSqueeze) {
  active = span > 0.0f;
  frameCache = nullptr;
  if (!active) return;
  cx_ = (m.eyeLCenterX + m.eyeRCenterX) * 0.5f;
  cy_ = (m.eyeLCenterY + m.eyeRCenterY) * 0.5f;
  size_ = span;
  invSize_ = 1.0f / span;
  const float angle = std::atan2(m.eyeLCenterY - m.eyeRCenterY, m.eyeLCenterX - m.eyeRCenterX);
  c_ = std::cos(angle);
  s_ = std::sin(angle);
  cInvSize_ = c_ * invSize_;
  sInvSize_ = s_ * invSize_;
  chin = m.faceTurn.has_value() ? m.faceTurn->chinHeight : 1.0f;
  invChin_ = 1.0f / std::max(1e-5f, chin);
  mouth = std::max(0.35f, ((m.mouthCenterY - cy_) * c_ - (m.mouthCenterX - cx_) * s_) * invSize_);
  eyeAngle = angle;
  yaw_ = yaw;
  pitch_ = pitch;
  up_ = std::max(0.0f, pitch);
  down_ = std::max(0.0f, -pitch);
  turnAbs_ = std::min(1.0f, std::fabs(yaw));
  turnSign_ = SignF(yaw);
  const float lift = pitch * 0.295f;
  sinX_ = std::sin(turnRad) * turnSign_ * turnAbs_;
  cosX_ = 1.0f - (1.0f - turnSqueeze) * turnAbs_;
  sinY_ = std::sin(lift);
  cosY_ = std::cos(lift);
  cosXm1_ = cosX_ - 1.0f;
  cosYm1_ = cosY_ - 1.0f;
  tilt_ = -sinX_ * (kTiltUp * std::max(0.0f, sinY_) + kTiltDown * std::max(0.0f, -sinY_));
  const float pf = (pitch + 1.0f) * 0.5f;
  eyeSwayM1_ = SampleTable5(kEyeSway, pf) - 1.0f;
  mouthSwayM1_ = SampleTable5(kMouthSway, pf) - 1.0f;
  noseSwayM1_ = SampleTable5(kNoseSway, pf) - 1.0f;
  chinLiftCoeff_ = chin * up_ * turnAbs_ * (1.6f - 0.6f * turnAbs_);
  foreshortenNonEye_ = 0.11f * up_ * up_ + 0.095f * down_ * down_;
  duPinchCoeff_ = 0.035f * up_ * up_ + 0.018f * down_ * down_;
}

void SkullSurface::PrepareFrameCache(SkullFrameCache& cache, bool buildBlush, bool buildEar) {
  cache.hairValid = false;
  cache.faceCorrValid[0] = false;
  cache.faceCorrValid[1] = false;
  cache.faceCorrValid[2] = false;
  frameCache = &cache;
  if (!active || (yaw_ == 0.0f && pitch_ == 0.0f)) return;

  BuildBlendedHairGrid(HairKind::BANGS, yaw_, pitch_, cache.hairGrids[0]);
  BuildBlendedHairGrid(HairKind::SIDE, yaw_, pitch_, cache.hairGrids[1]);
  BuildBlendedHairGrid(HairKind::BACK, yaw_, pitch_, cache.hairGrids[2]);
  BuildBlendedHairGrid(HairKind::HEADWEAR, yaw_, pitch_, cache.hairGrids[3]);
  cache.hairValid = true;

  if (profile && profile->valid && yaw_ != 0.0f && profile->L.size() >= 2) {
    // Pad by +/-40 profile rows (+/-0.80 in skull v) so forehead & chin vertices also hit the 1D LUT!
    constexpr int kPadRows = 40;
    const int baseRows = static_cast<int>(profile->L.size());
    const int totalRows = baseRows + kPadRows * 2;
    const float vStart = profile->v0 - static_cast<float>(kPadRows) * profile->step;
    const float invSpan = 1.0f / std::max(1e-6f, profile->bot - profile->top);
    const float w = profile->width * turnSign_;
    cache.faceCorrV0 = vStart;
    cache.faceCorrInvStep = 1.0f / std::max(1e-6f, profile->step);

    auto fillRoleGroup = [&](int groupIdx, PartRole role) {
      auto& rows = cache.faceCorrRows[groupIdx];
      rows.resize(static_cast<size_t>(totalRows));
      const bool isBlush = (role == PartRole::BLUSH);
      const bool isFaceBase = (role == PartRole::FACE_BASE);
      const float curvature = isFaceBase ? 0.6f : 0.0f;
      const float sinY024 = sinY_ * 0.24f;
      for (int i = 0; i < totalRows; ++i) {
        const float v = vStart + static_cast<float>(i) * profile->step;
        const int srcIdx = std::clamp(i - kPadRows, 0, baseRows - 1);
        const float l0 = profile->L[static_cast<size_t>(srcIdx)];
        const float r0 = profile->R[static_cast<size_t>(srcIdx)];
        const float f = (v - profile->top) * invSpan;
        const float near = TurnShift(kTurnNear, yaw_, pitch_, f);
        const float far = TurnShift(kTurnFar, yaw_, pitch_, f);

        // Compute all v-only terms ONCE per row and share across levelL, levelR, duL, duR!
        const float cap = 1.0f - Smooth((v + 1.0f) * (1.0f / 0.85f));
        const float omCap = 1.0f - cap;
        const float jaw = Smooth((v - 0.18f) * (1.0f / 0.83f));
        const float hSinY024 = (v + 0.34f) * sinY024;
        const float sideL = std::min(1.24f, std::fabs(l0));
        const float sideR = std::min(1.24f, std::fabs(r0));
        const float sideL2 = sideL * sideL;
        const float sideR2 = sideR * sideR;
        const float shellL = 0.32f - 0.12f * sideL2;
        const float shellR = 0.32f - 0.12f * sideR2;

        float levelL = 0.0f, levelR = 0.0f;
        float duL = 0.0f, duR = 0.0f;

        if (isBlush) {
          levelL = pivotU - l0 * duPinchCoeff_;
          levelR = pivotU - r0 * duPinchCoeff_;
          const float zBase = 0.83f - 0.12f * jaw;
          const float zL = (zBase - 0.42f * sideL2) * omCap + shellL * cap;
          const float zR = (zBase - 0.42f * sideR2) * omCap + shellR * cap;
          const float blushBias = pivotU + yaw_ * 0.01f;
          const float uSlope = cosXm1_ - duPinchCoeff_;
          duL = l0 * uSlope + (zL * cosY_ + hSinY024) * sinX_ + blushBias;
          duR = r0 * uSlope + (zR * cosY_ + hSinY024) * sinX_ + blushBias;
        } else {
          const float vd = v * invChin_;
          const float cheekBand = Smooth((vd + 0.26f) * (1.0f / 0.70f));
          const float contour = Smooth((vd - 0.55f) * (1.0f / 0.45f));
          const float eyeBand = Smooth((vd + 0.45f) * (1.0f / 0.45f)) * (1.0f - Smooth((vd - 0.3f) * 2.5f));
          const float underJaw = Smooth((vd - 0.2f) * (1.0f / 0.45f));
          const float uGain = 0.085f * up_ * eyeBand + 0.145f * up_ * underJaw + 0.06f * up_ * contour - 0.035f * down_ * cheekBand;
          const float fwCommon = omCap * (1.0f - Smooth((vd - 0.96f) * (1.0f / 0.42f)));
          const float fwL = fwCommon * (1.0f - Smooth((sideL - 1.06f) * (1.0f / 0.34f)));
          const float fwR = fwCommon * (1.0f - Smooth((sideR - 1.06f) * (1.0f / 0.34f)));
          levelL = pivotU + fwL * l0 * uGain;
          levelR = pivotU + fwR * r0 * uGain;

          const float temple = 0.28f + 0.06f * jaw;
          const float cheekScale = 0.43f - 0.28f * jaw;
          const float rimL = Smooth((sideL - 0.56f) * (1.0f / 0.53f));
          const float rimR = Smooth((sideR - 0.56f) * (1.0f / 0.53f));
          const float omRimL = 1.0f - rimL;
          const float omRimR = 1.0f - rimR;
          const float zL = (temple + omRimL * cheekScale) * omCap + shellL * cap;
          const float zR = (temple + omRimR * cheekScale) * omCap + shellR * cap;
          const float flatScale = 0.58f * curvature * omCap;
          const float flatL = 0.42f + flatScale * omRimL;
          const float flatR = 0.42f + flatScale * omRimR;

          const float under = Smooth((vd - 0.05f) * (1.0f / 0.3f)) * (1.0f - Smooth((vd - 0.62f) * (1.0f / 0.3f)));
          const float subTerm = 0.075f * under - 0.03f * (1.0f - Smooth((vd + 0.1f) * (1.0f / 0.3f)));
          const float farL = Smooth((l0 * turnSign_ - 0.45f) * 2.0f);
          const float farR = Smooth((r0 * turnSign_ - 0.45f) * 2.0f);
          const float contour14 = 0.14f * contour;

          duL = l0 * cosXm1_ * flatL + (zL * cosY_ + hSinY024) * sinX_ + pivotU +
                fwL * (l0 * uGain + yaw_ * (contour14 - 0.038f * rimL - farL * subTerm));
          duR = r0 * cosXm1_ * flatR + (zR * cosY_ + hSinY024) * sinX_ + pivotU +
                fwR * (r0 * uGain + yaw_ * (contour14 - 0.038f * rimR - farR * subTerm));

          if (isFaceBase) {
            const float underFh = Smooth((-0.95f - v) * (1.0f / 0.65f));
            if (underFh > 0.0f) {
              float hduL = 0.0f, hdvL = 0.0f, hduR = 0.0f, hdvR = 0.0f;
              SampleBlendedHairGrid(HairKind::BANGS, cache.hairGrids[0], l0, v, hduL, hdvL, false);
              SampleBlendedHairGrid(HairKind::BANGS, cache.hairGrids[0], r0, v, hduR, hdvR, false);
              if (crownSeal) {
                const float crownW = Smooth((-1.15f - v) * (1.0f / 0.65f));
                if (crownW > 0.0f) {
                  float sduL = 0.0f, sdvL = 0.0f, sduR = 0.0f, sdvR = 0.0f;
                  SampleBlendedHairGrid(HairKind::SIDE, cache.hairGrids[1], l0, v, sduL, sdvL, false);
                  SampleBlendedHairGrid(HairKind::SIDE, cache.hairGrids[1], r0, v, sduR, sdvR, false);
                  hduL += (sduL - hduL) * crownW;
                  hduR += (sduR - hduR) * crownW;
                }
              }
              const float hairTargetL = hduL - neckU;
              const float hairTargetR = hduR - neckU;
              levelL += (hairTargetL - levelL) * underFh;
              levelR += (hairTargetR - levelR) * underFh;
              duL += (hairTargetL - duL) * underFh;
              duR += (hairTargetR - duR) * underFh;
            }
          }
        }
        float targetL = levelL + w * (yaw_ > 0.0f ? near : far) - pivotU;
        float targetR = levelR + w * (yaw_ > 0.0f ? far : near) - pivotU;

        const float w0 = r0 - l0;
        const float fold = 0.35f * w0 - (w0 + targetR - targetL);
        if (fold > 0.0f) {
          targetL -= fold * 0.5f;
          targetR += fold * 0.5f;
        }
        rows[static_cast<size_t>(i)] = {l0, r0, targetL - duL, targetR - duR};
      }
      cache.faceCorrValid[groupIdx] = true;
    };

    fillRoleGroup(0, PartRole::FACE_BASE);
    if (buildBlush) fillRoleGroup(1, PartRole::BLUSH);
    if (buildEar) fillRoleGroup(2, PartRole::EAR);
  }
}

float SkullSurface::StrandWeight(float px, float py) const {
  return Smooth((-(px - cx_) * sInvSize_ + (py - cy_) * cInvSize_ + 0.55f) / 1.4f);
}

void SkullSurface::OffsetLevel(float u, float v, PartRole role) {
  const float savedSinX = sinX_;
  const float savedCosX = cosX_;
  const float savedCosXm1 = cosXm1_;
  const float savedYaw = yaw_;
  const float savedTurnAbs = turnAbs_;
  const float savedTurnSign = turnSign_;
  const float savedTilt = tilt_;
  const float savedChinLift = chinLiftCoeff_;
  sinX_ = 0.0f;
  cosX_ = 1.0f;
  cosXm1_ = 0.0f;
  yaw_ = 0.0f;
  turnAbs_ = 0.0f;
  turnSign_ = 0.0f;
  tilt_ = 0.0f;
  chinLiftCoeff_ = 0.0f;
  Offset(u, v, role, false);
  sinX_ = savedSinX;
  cosX_ = savedCosX;
  cosXm1_ = savedCosXm1;
  yaw_ = savedYaw;
  turnAbs_ = savedTurnAbs;
  turnSign_ = savedTurnSign;
  tilt_ = savedTilt;
  chinLiftCoeff_ = savedChinLift;
}

void SkullSurface::Offset(float u, float v, PartRole role, bool feature) {
  const HairKind kind = HairKindOf(role);
  auto evalHair = [&](HairKind hk, float hu, float hv, float& outDu, float& outDv, bool onLimb) {
    if (frameCache && frameCache->hairValid) {
      const int idx = static_cast<int>(hk) - 1;
      if (idx >= 0 && idx < 4) {
        SampleBlendedHairGrid(hk, frameCache->hairGrids[idx], hu, hv, outDu, outDv, onLimb);
        return;
      }
    }
    HairKeyformOffset(hk, hu, hv, yaw_, pitch_, outDu, outDv, onLimb);
  };
  if (kind != HairKind::NONE) {
    if (hasAnchor_) {
      u = anchorU_;
      v = anchorV_;
    }
    float hdu = 0.0f, hdv = 0.0f;
    if (crownSeal && !hasAnchor_) {
      if (role == PartRole::MAID_HEADDRESS) {
        // Seal the maid headband arch tightly to the near-side hair crown and downward
        // pitch while preserving gentle HEADWEAR tuck on the far side and upward pitch
        // for crisp 3D depth when 9-axis per-part FFD grids are disabled.
        float sdu = 0.0f, sdv = 0.0f, wdu = 0.0f, wdv = 0.0f;
        evalHair(HairKind::SIDE, u, v, sdu, sdv, false);
        evalHair(HairKind::HEADWEAR, u, v, wdu, wdv, false);
        const float sg = yaw_ < 0.0f ? -1.0f : 1.0f;
        const float farT = Smooth((u * sg - 0.25f) / 0.90f) * 0.45f;
        const float upT = Clamp01(pitch_) * 0.55f;
        hdu = sdu + (wdu - sdu) * farT;
        hdv = sdv + (wdv - sdv) * upT;
      } else if (role == PartRole::AHOGE) {
        // Keep the ahoge root seated on the sealed crown parting instead of lagging
        // behind with back-of-head HEADWEAR offsets.
        evalHair(HairKind::SIDE, u, v, hdu, hdv, false);
      } else if (role == PartRole::HAIR_BANGS) {
        evalHair(HairKind::BANGS, u, v, hdu, hdv, false);
        // Keep 100% full 3D DomeTurn depth on forehead/eye bangs (v >= -1.15), while
        // smoothly converging the top crown scalp (v < -1.15) into HairKind::SIDE so
        // crown base, side hair, and headband never split apart on full-strength 3D turns.
        const float crownW = Smooth((-1.15f - v) / 0.65f);
        if (crownW > 0.0f) {
          float sdu = 0.0f, sdv = 0.0f;
          evalHair(HairKind::SIDE, u, v, sdu, sdv, false);
          hdu += (sdu - hdu) * crownW;
          hdv += (sdv - hdv) * crownW;
        }
      } else {
        evalHair(kind, u, v, hdu, hdv, false);
      }
    } else {
      evalHair(kind, u, v, hdu, hdv, hasAnchor_);
    }
    du_ = hdu - neckU;
    dv_ = hdv - neckV;
    return;
  }

  const float cap = 1.0f - Smooth((v + 1.0f) / 0.85f);
  const float side = std::min(1.24f, std::fabs(u));
  const float rim = Smooth((side - 0.56f) / 0.53f);
  const float jaw = Smooth((v - 0.18f) / 0.83f);
  const float shell = 0.32f - 0.12f * side * side;
  const float temple = 0.28f + 0.06f * jaw;
  const float cheek = temple + (1.0f - rim) * (0.43f - 0.28f * jaw);
  float z = temple;
  float curvature = 0.0f;
  const bool lipsRole =
      (static_cast<int>(role) >= static_cast<int>(PartRole::MOUTH_CLOSED) &&
       static_cast<int>(role) <= static_cast<int>(PartRole::MOUTH_GENERIC)) ||
      role == PartRole::MOUTH_TONGUE_OUT;
  if (feature || role == PartRole::BLUSH) {
    z = 0.83f - 0.42f * side * side - 0.12f * jaw +
        (role == PartRole::NOSE ? 0.12f : (lipsRole ? 0.07f : 0.0f));
    curvature = 1.0f;
  } else if (role == PartRole::FACE_BASE || role == PartRole::FACE_EXTRA) {
    z = cheek;
    curvature = 0.6f;
  } else if (role == PartRole::EAR) {
    z = cheek;
  } else {
    z = 0.39f;
  }
  z += (shell - z) * cap;

  const float h = v + 0.34f;
  const float dz = z * cosY_ + h * sinY_ * 0.24f;
  const float flatten =
      (feature || role == PartRole::BLUSH) ? 1.0f : (0.42f + 0.58f * curvature * (1.0f - rim) * (1.0f - cap));
  float du = u * cosXm1_ * flatten + dz * sinX_ + pivotU;
  float dv = h * cosYm1_ * 0.65f - z * sinY_ + tilt_ * u * 0.74f;

  const float up = up_;
  const float down = down_;
  const float depth = chin;
  const float vd = v * invChin_;
  const float lower = Smooth((vd - 0.25f) * (1.0f / 0.73f));
  const float turn = yaw_;
  const float cross = tilt_ * u;
  const float chinLift = chinLiftCoeff_ * lower;

  if (feature || role == PartRole::BLUSH) {
    const bool nose = role == PartRole::NOSE;
    if (feature) {
      const float swayM1 = nose ? noseSwayM1_ : (lipsRole ? mouthSwayM1_ : eyeSwayM1_);
      du += dz * sinX_ * swayM1;
    }
    const float center = lipsRole ? mouth : (nose ? mouth * 0.5f : 0.0f);
    const bool eye = static_cast<int>(role) >= static_cast<int>(PartRole::EYE_SCLERA) &&
                     static_cast<int>(role) <= static_cast<int>(PartRole::EYE_GENERIC);
    const float farEye = Smooth((u * turnSign_ + 0.2f) * 2.5f);
    const float eyeOpen = kEyeOpenUp * up + kEyeOpenDown * down +
                          turnAbs_ * (farEye * (kEyeFarUp * up - kEyeFarDown * down) + (1.0f - farEye) * kEyeNearDown * down);
    const float foreshorten = (v - center) * (eye ? eyeOpen : foreshortenNonEye_);
    const float arc = std::min(1.0f, side * side);
    const float rise = nose ? 0.16f : (lipsRole ? 0.145f : 0.125f);
    const float fall = nose ? 0.23f : (lipsRole ? 0.20f : 0.225f);
    dv = depth * ((fall - 0.066f * arc) * down - (rise - 0.095f * arc) * up) -
         foreshorten + cross - 0.07f * chinLift;
    if (static_cast<int>(role) >= static_cast<int>(PartRole::EYE_IRIS) &&
        static_cast<int>(role) <= static_cast<int>(PartRole::EYE_STARRY)) {
      dv += depth * (0.022f * down - 0.012f * up);
    }
    du += turn * (nose ? 0.058f : (lipsRole ? 0.04f : 0.01f));
    du -= u * duPinchCoeff_;
  } else if (role == PartRole::FACE_BASE || role == PartRole::FACE_EXTRA || role == PartRole::EAR) {
    const float cheekBand = Smooth((vd + 0.26f) * (1.0f / 0.70f));
    const float contour = Smooth((vd - 0.55f) * (1.0f / 0.45f));
    const float faceWeight =
        (1.0f - cap) * (1.0f - Smooth((side - 1.06f) * (1.0f / 0.34f))) *
        (1.0f - Smooth((vd - 0.96f) * (1.0f / 0.42f)));
    const float jawY =
        depth * (down * (0.17f - 0.115f * lower) - up * (0.20f - 0.235f * lower)) * (1.0f - 0.8f * rim) +
        (sinY_ > 0.0f ? cross * (1.0f - lower) : cross * (1.0f - 0.6f * lower)) - 0.09f * chinLift;
    dv += faceWeight * (jawY - dv);
    const float eyeBand = Smooth((vd + 0.45f) * (1.0f / 0.45f)) * (1.0f - Smooth((vd - 0.3f) * 2.5f));
    const float underJaw = Smooth((vd - 0.2f) * (1.0f / 0.45f));
    du += faceWeight * (u * (0.085f * up * eyeBand + 0.145f * up * underJaw + 0.06f * up * contour -
                             0.035f * down * cheekBand) +
                        turn * (0.14f * contour - 0.038f * rim));
    const float far = Smooth((u * turnSign_ - 0.45f) * 2.0f);
    const float under = Smooth((vd - 0.05f) * (1.0f / 0.3f)) * (1.0f - Smooth((vd - 0.62f) * (1.0f / 0.3f)));
    du -= faceWeight * turn * far * (0.075f * under - 0.03f * (1.0f - Smooth((vd + 0.1f) * (1.0f / 0.3f))));
  }

  if (role == PartRole::FACE_BASE || role == PartRole::FACE_EXTRA) {
    const float under = Smooth((-0.95f - v) / 0.65f);
    if (under > 0.0f) {
      float hdu = 0.0f, hdv = 0.0f;
      evalHair(HairKind::BANGS, u, v, hdu, hdv, false);
      if (crownSeal) {
        const float crownW = Smooth((-1.15f - v) / 0.65f);
        if (crownW > 0.0f) {
          float sdu = 0.0f, sdv = 0.0f;
          evalHair(HairKind::SIDE, u, v, sdu, sdv, false);
          hdu += (sdu - hdu) * crownW;
          hdv += (sdv - hdv) * crownW;
        }
      }
      du += (hdu - neckU - du) * under;
      dv += (hdv - neckV - dv) * under;
    }
  }
  du_ = du;
  dv_ = dv;
}

void SkullSurface::Project(float px, float py, PartRole role, bool feature) {
  if (yaw_ == 0.0f && pitch_ == 0.0f) {
    x = px;
    y = py;
    return;
  }
  const float dxp = px - cx_;
  const float dyp = py - cy_;
  const float u = dxp * cInvSize_ + dyp * sInvSize_;
  const float v = -dxp * sInvSize_ + dyp * cInvSize_;
  Offset(u, v, role, feature);
  float du = du_;
  const float dv = dv_;

  const bool faceRole = role == PartRole::FACE_BASE || role == PartRole::FACE_EXTRA || role == PartRole::BLUSH;
  if (profile && profile->valid && yaw_ != 0.0f && (faceRole || role == PartRole::EAR)) {
    float l0 = 0.0f, r0 = 0.0f, cL = 0.0f, cR = 0.0f;
    const int grp = (role == PartRole::BLUSH) ? 1 : (role == PartRole::EAR ? 2 : 0);
    if (frameCache && frameCache->faceCorrValid[grp] && !frameCache->faceCorrRows[grp].empty()) {
      const auto& rows = frameCache->faceCorrRows[grp];
      const float ft = (v - frameCache->faceCorrV0) * frameCache->faceCorrInvStep;
      if (ft >= 0.0f && ft <= static_cast<float>(rows.size() - 1)) {
        const int idx = std::min(static_cast<int>(rows.size()) - 2, static_cast<int>(ft));
        const float frac = ft - static_cast<float>(idx);
        const auto& a = rows[static_cast<size_t>(idx)];
        const auto& b = rows[static_cast<size_t>(idx + 1)];
        l0 = a.l0 + (b.l0 - a.l0) * frac;
        r0 = a.r0 + (b.r0 - a.r0) * frac;
        cL = a.cL + (b.cL - a.cL) * frac;
        cR = a.cR + (b.cR - a.cR) * frac;
      } else {
        EdgesAt(v, l0, r0);
        const float f = (v - profile->top) / (profile->bot - profile->top);
        const float w = profile->width * turnSign_;
        const float near = TurnShift(kTurnNear, yaw_, pitch_, f);
        const float far = TurnShift(kTurnFar, yaw_, pitch_, f);
        OffsetLevel(l0, v, role);
        float targetL = du_ + w * (yaw_ > 0.0f ? near : far) - pivotU;
        OffsetLevel(r0, v, role);
        float targetR = du_ + w * (yaw_ > 0.0f ? far : near) - pivotU;
        const float w0 = r0 - l0;
        const float fold = 0.35f * w0 - (w0 + targetR - targetL);
        if (fold > 0.0f) { targetL -= fold * 0.5f; targetR += fold * 0.5f; }
        Offset(l0, v, role, false);
        cL = targetL - du_;
        Offset(r0, v, role, false);
        cR = targetR - du_;
      }
    } else {
      EdgesAt(v, l0, r0);
      const float f = (v - profile->top) / (profile->bot - profile->top);
      const float w = profile->width * SignF(yaw_);
      const float near = TurnShift(kTurnNear, yaw_, pitch_, f);
      const float far = TurnShift(kTurnFar, yaw_, pitch_, f);

      OffsetLevel(l0, v, role);
      float targetL = du_ + w * (yaw_ > 0.0f ? near : far) - pivotU;
      OffsetLevel(r0, v, role);
      float targetR = du_ + w * (yaw_ > 0.0f ? far : near) - pivotU;

      const float w0 = r0 - l0;
      const float fold = 0.35f * w0 - (w0 + targetR - targetL);
      if (fold > 0.0f) {
        targetL -= fold * 0.5f;
        targetR += fold * 0.5f;
      }
      Offset(l0, v, role, false);
      cL = targetL - du_;
      Offset(r0, v, role, false);
      cR = targetR - du_;
    }

    const float w0 = r0 - l0;
    const float t = (u - l0) / std::max(1e-3f, w0);
    float corr = cL * (1.0f - Smooth(t / 0.65f)) + cR * Smooth((t - 0.35f) / 0.65f);
    const float narrow = 1.0f - Smooth((w0 / profile->width - 0.25f) / 0.45f);
    if (narrow > 0.0f) {
      const float tu = (u - (l0 + r0) * 0.5f) / std::max(w0, 0.12f * profile->width) + 0.5f;
      corr += (cL + (cR - cL) * Smooth(tu) - corr) * narrow;
    }
    if (!faceRole) {
      const float outside = std::max({l0 - u, u - r0, 0.0f});
      corr *= (1.0f - Smooth(outside / 0.6f)) * (1.0f - Smooth((v - profile->bot) / 0.5f));
    } else if (crownSeal && (role == PartRole::FACE_BASE || role == PartRole::FACE_EXTRA)) {
      corr *= 1.0f - Smooth((-1.15f - v) / 0.45f);
    }
    du += corr;
  }
  x = px + (du * c_ - dv * s_) * size_;
  y = py + (du * s_ + dv * c_) * size_;
}

// ---------------------------------------------------------------------------
// MultiPendulumChain
// ---------------------------------------------------------------------------

void MultiPendulumChain::Configure(
    const std::vector<PendulumNodeConfig>& configs,
    const PendulumAsymmetry& asym,
    const PendulumSoftLimits& limits) {
  configs_ = configs;
  asym_ = asym;
  limits_ = limits;
  if (nodes_.size() != configs_.size()) {
    nodes_.assign(configs_.size(), {});
    pending_ = pendingTarget_ = pendingImpulse_ = 0.0f;
  }
}

void MultiPendulumChain::Reset() {
  pending_ = pendingTarget_ = pendingImpulse_ = 0.0f;
  for (auto& n : nodes_) {
    n.angle = 0.0f;
    n.vel = 0.0f;
    n.prevAngle = 0.0f;
  }
}

float MultiPendulumChain::StrandOutput(float y) const {
  const float outKnee = limits_.outKnee;
  const float outLimit = limits_.outLimit;
  if (asym_.enabled) {
    const float outY = y * asym_.outwardSign;
    if (outY >= 0.0f) {
      if (outY <= outKnee) return y;
      const float span = std::max(1e-4f, outLimit - outKnee);
      return (outKnee + span * std::tanh((outY - outKnee) / span)) * asym_.outwardSign;
    }
    const float inY = -outY;
    const float inKnee = asym_.inwardKnee + 0.06f;
    if (inY <= inKnee) return y;
    const float span = std::max(1e-4f, asym_.inwardSpan);
    return -(inKnee + span * std::tanh((inY - inKnee) / span)) * asym_.outwardSign;
  }
  const float ay = std::fabs(y);
  if (ay <= outKnee) return y;
  const float span = std::max(1e-4f, outLimit - outKnee);
  const float s = outKnee + span * std::tanh((ay - outKnee) / span);
  return y < 0.0f ? -s : s;
}

void MultiPendulumChain::StepInto(
    float dt,
    float targetAngle,
    float rootImpulse,
    float stiffnessMult,
    float dampingMult,
    float* outStages) {
  const float frameSteps = dt / kStrandSubstep;
  const float total = pending_ + frameSteps;
  const int steps = static_cast<int>(std::floor(total + 1e-9f));
  const float h = kStrandSubstep;

  for (int s = 0; s < steps; ++s) {
    const float fresh = s == 0 ? (1.0f - pending_) : 1.0f;
    const float target = s == 0 ? (pendingTarget_ + targetAngle * fresh) : targetAngle;
    float parentAccel = s == 0 ? (pendingImpulse_ + rootImpulse * fresh) : rootImpulse;
    float parentAngle = target;

    for (size_t i = 0; i < nodes_.size(); ++i) {
      const auto& cfg = configs_[i];
      auto& st = nodes_[i];
      st.prevAngle = st.angle;

      const float k = (cfg.stiffness * stiffnessMult) / std::max(0.35f, cfg.length);
      const float c = cfg.damping * dampingMult;
      const float knee = limits_.springKnee / cfg.scale;
      float limitForce = 0.0f;
      float damp = c;

      if (asym_.enabled) {
        const float sign = asym_.outwardSign;
        const float outAngle = st.angle * sign;
        const float outY = outAngle * cfg.scale;
        const float outVel = st.vel * sign * cfg.scale;

        if (outY > limits_.brakeStart) {
          const float p = Clamp01((outY - limits_.brakeStart) / std::max(1e-4f, limits_.brakeEnd - limits_.brakeStart));
          const float sp = p * p * (3.0f - 2.0f * p);
          const float dirW = 0.5f + 0.5f * std::tanh(outVel / kStrandVelScale);
          const float brakeCrit = kStrandBrakeCritMult * std::sqrt(k);
          damp = std::max(damp, c + (brakeCrit - c) * sp * dirW);
        }

        if (outAngle > knee) {
          const float over = outAngle - knee;
          const float cushion = kStrandSpringCushion / cfg.scale;
          const float u = over < cushion ? (over / cushion) : 1.0f;
          const float effK = k * kStrandLimitStiffness * u;
          limitForce -= over * effK * sign;
          const float crit = 2.0f * std::sqrt(k + effK);
          const float baseGap = std::max(0.0f, 2.0f * std::sqrt(k) - c);
          damp = std::max(damp, crit - baseGap * (1.0f - u));
        }

        const float approachStart = asym_.approachStart / cfg.scale;
        const float approachEnd = -(asym_.inwardKnee + 0.06f) / cfg.scale;
        if (outAngle < approachStart) {
          const float prog = Clamp01((approachStart - outAngle) / std::max(1e-4f, approachStart - approachEnd));
          const float smoothProg = prog * prog * (3.0f - 2.0f * prog);
          const float inwardMove = 0.25f + 0.75f * (0.5f + 0.5f * std::tanh(-outVel / kStrandVelScale));
          const float cheekCrit = 2.15f * std::sqrt(k);
          damp = std::max(damp, c + (cheekCrit - c) * smoothProg * inwardMove);
        }

        const float inKnee = asym_.inwardKnee / cfg.scale;
        if (outAngle < -inKnee) {
          const float over = -inKnee - outAngle;
          const float cushion = 0.28f / cfg.scale;
          const float u = over < cushion ? (over / cushion) : 1.0f;
          const float w = u * u * (3.0f - 2.0f * u);
          const float effK = k * 4.5f * w;
          limitForce += over * effK * sign;
          const float crit = 2.0f * std::sqrt(k + effK);
          damp = std::max(damp, c + (crit - c) * u);
        }
      } else {
        const float absY = std::fabs(st.angle) * cfg.scale;
        if (absY > limits_.brakeStart) {
          const float sign = st.angle >= 0.0f ? 1.0f : -1.0f;
          const float outVel = st.vel * sign * cfg.scale;
          const float p = Clamp01((absY - limits_.brakeStart) / std::max(1e-4f, limits_.brakeEnd - limits_.brakeStart));
          const float sp = p * p * (3.0f - 2.0f * p);
          const float dirW = 0.5f + 0.5f * std::tanh(outVel / kStrandVelScale);
          const float brakeCrit = kStrandBrakeCritMult * std::sqrt(k);
          damp = std::max(damp, c + (brakeCrit - c) * sp * dirW);
        }
        const float over = st.angle > knee ? (st.angle - knee) : (st.angle < -knee ? (st.angle + knee) : 0.0f);
        if (over != 0.0f) {
          const float absOver = std::fabs(over);
          const float cushion = kStrandSpringCushion / cfg.scale;
          const float u = absOver < cushion ? (absOver / cushion) : 1.0f;
          const float effK = k * kStrandLimitStiffness * u;
          limitForce = -over * effK;
          const float crit = 2.0f * std::sqrt(k + effK);
          const float baseGap = std::max(0.0f, 2.0f * std::sqrt(k) - c);
          damp = std::max(damp, crit - baseGap * (1.0f - u));
        }
      }

      st.vel += ((parentAngle - st.angle) * k + parentAccel * cfg.reaction + limitForce) * h;
      st.vel *= std::exp(-damp * h);
      st.angle += st.vel * h;

      const float segVel = (st.angle - st.prevAngle) / h;
      parentAccel = parentAccel * 0.45f + segVel * 0.95f;
      parentAngle = st.angle * 0.85f + target * 0.15f;
    }
  }

  if (steps > 0) {
    pending_ = std::max(0.0f, total - static_cast<float>(steps));
    pendingTarget_ = targetAngle * pending_;
    pendingImpulse_ = rootImpulse * pending_;
  } else {
    pending_ = total;
    pendingTarget_ += targetAngle * frameSteps;
    pendingImpulse_ += rootImpulse * frameSteps;
  }

  for (size_t i = 0; i < nodes_.size(); ++i) {
    const auto& st = nodes_[i];
    outStages[i] = StrandOutput((st.prevAngle + (st.angle - st.prevAngle) * pending_) * configs_[i].scale);
  }
}

}  // namespace langrig
