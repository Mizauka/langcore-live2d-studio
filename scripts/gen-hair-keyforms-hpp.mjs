#!/usr/bin/env node
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { HAIR_KEYFORMS } from '../src/engine/hairKeyforms.ts';

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const OUT_PATH = path.join(REPO_ROOT, 'native', 'src', 'langrig_hair_keyforms.hpp');

function fmtArray(name, arr, cols) {
  const lines = [];
  for (let i = 0; i < arr.length; i += cols) {
    lines.push('  ' + arr.slice(i, i + cols).map((v) => `${v}.0f`).join(', ') + ',');
  }
  return `inline constexpr float ${name}[${arr.length}] = {\n${lines.join('\n')}\n};`;
}

const chunks = [];
chunks.push(`#pragma once
// Auto-generated from src/engine/hairKeyforms.ts via scripts/gen-hair-keyforms-hpp.mjs
// Do not edit hand-transcribed numbers; regenerate if hairKeyforms.ts changes.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace langrig {

enum class HairKind : uint8_t {
  NONE = 0,
  BANGS = 1,
  SIDE = 2,
  BACK = 3,
  HEADWEAR = 4,
};

struct HairDome {
  bool present = false;
  float width = 1.0f;
  float top = -1.0f;
  float equator = 0.0f;
  float tipV = 0.0f;
  float tipEnd = 1.0f;
  float tipKeep = 1.0f;
  const float* profile = nullptr;
  int profileLen = 0;
};

struct HairKeyformsData {
  const float* turn;
  const float* up;
  const float* down;
  const float* turnUpU;
  const float* turnUpV;
  const float* turnDownU;
  const float* turnDownV;
  HairDome dome;
};

namespace hair_detail {
inline constexpr float kU0 = -2.4f;
inline constexpr float kV0 = -2.4f;
inline constexpr float kStep = 0.4f;
inline constexpr int kNu = 13;
inline constexpr int kNv = 11;
inline constexpr int kHalf = 7;
`);

for (const kind of ['bangs', 'side', 'back', 'headwear']) {
  const k = HAIR_KEYFORMS[kind];
  const p = `k_${kind}_`;
  chunks.push(fmtArray(`${p}turn`, k.turn, 13));
  chunks.push(fmtArray(`${p}up`, k.up, 7));
  chunks.push(fmtArray(`${p}down`, k.down, 7));
  chunks.push(fmtArray(`${p}turnUpU`, k.turnUpU, 13));
  chunks.push(fmtArray(`${p}turnUpV`, k.turnUpV, 13));
  chunks.push(fmtArray(`${p}turnDownU`, k.turnDownU, 13));
  chunks.push(fmtArray(`${p}turnDownV`, k.turnDownV, 13));
  if (k.dome) {
    chunks.push(
      `inline constexpr float ${p}domeProfile[${k.dome.profile.length}] = { ${k.dome.profile.map((v) => `${v}f`).join(', ')} };`
    );
  }
}

chunks.push(`
inline const HairKeyformsData& GetHairKeyforms(HairKind kind) {
  static const HairKeyformsData kBangs = {
    k_bangs_turn, k_bangs_up, k_bangs_down, k_bangs_turnUpU, k_bangs_turnUpV, k_bangs_turnDownU, k_bangs_turnDownV,
    ${HAIR_KEYFORMS.bangs.dome
      ? `{ true, ${HAIR_KEYFORMS.bangs.dome.width}f, ${HAIR_KEYFORMS.bangs.dome.top}f, ${HAIR_KEYFORMS.bangs.dome.equator}f, ${HAIR_KEYFORMS.bangs.dome.tipV}f, ${HAIR_KEYFORMS.bangs.dome.tipEnd}f, ${HAIR_KEYFORMS.bangs.dome.tipKeep}f, k_bangs_domeProfile, ${HAIR_KEYFORMS.bangs.dome.profile.length} }`
      : '{ false }'}
  };
  static const HairKeyformsData kSide = {
    k_side_turn, k_side_up, k_side_down, k_side_turnUpU, k_side_turnUpV, k_side_turnDownU, k_side_turnDownV,
    { false }
  };
  static const HairKeyformsData kBack = {
    k_back_turn, k_back_up, k_back_down, k_back_turnUpU, k_back_turnUpV, k_back_turnDownU, k_back_turnDownV,
    { false }
  };
  static const HairKeyformsData kHeadwear = {
    k_headwear_turn, k_headwear_up, k_headwear_down, k_headwear_turnUpU, k_headwear_turnUpV, k_headwear_turnDownU, k_headwear_turnDownV,
    { false }
  };
  switch (kind) {
    case HairKind::BANGS: return kBangs;
    case HairKind::SIDE: return kSide;
    case HairKind::BACK: return kBack;
    case HairKind::HEADWEAR:
    default: return kHeadwear;
  }
}

inline float SampleGrid(const float* f, int cols, float x, float y) {
  const float fx = std::clamp(x, 0.0f, static_cast<float>(cols) - 1.0001f);
  const float fy = std::clamp(y, 0.0f, static_cast<float>(kNv) - 1.0001f);
  const int i = static_cast<int>(std::floor(fx));
  const int j = static_cast<int>(std::floor(fy));
  const float a = fx - static_cast<float>(i);
  const float b = fy - static_cast<float>(j);
  const int k = j * cols + i;
  return ((f[k] * (1.0f - a) + f[k + 1] * a) * (1.0f - b) +
          (f[k + cols] * (1.0f - a) + f[k + cols + 1] * a) * b) * 0.01f;
}

inline float DomeTurn(const HairDome& d, float u, float v) {
  const float e = std::clamp((d.equator - v) / (d.equator - d.top), 0.0f, 1.0f);
  const float a = d.width * std::sqrt(std::max(0.0025f, 1.0f - e * e));
  const int n = d.profileLen - 1;
  const float f = (std::clamp(u / a, -1.0f, 1.0f) + 1.0f) * 0.5f * static_cast<float>(n);
  const int i = std::min(n - 1, static_cast<int>(std::floor(f)));
  const float x = d.profile[i] + (d.profile[i + 1] - d.profile[i]) * (f - static_cast<float>(i));
  const float tip = std::clamp((v - d.tipV) / (d.tipEnd - d.tipV), 0.0f, 1.0f);
  return a * x * (1.0f - (1.0f - d.tipKeep) * tip);
}

}  // namespace hair_detail

inline void HairKeyformOffset(
    HairKind kind,
    float u,
    float v,
    float yaw,
    float pitch,
    float& outDu,
    float& outDv,
    bool onLimb = false) {
  const auto& k = hair_detail::GetHairKeyforms(kind);
  const float t = std::min(1.0f, std::fabs(yaw));
  const float sg = yaw < 0.0f ? -1.0f : 1.0f;
  const float p = std::min(1.0f, std::fabs(pitch));
  const bool up = pitch >= 0.0f;
  const float x = (u * sg - hair_detail::kU0) / hair_detail::kStep;
  const float y = (v - hair_detail::kV0) / hair_detail::kStep;
  const float xs = std::fabs(u) / hair_detail::kStep;
  const float measured = hair_detail::SampleGrid(k.turn, hair_detail::kNu, x, y);
  float domeArgU = u * sg;
  if (onLimb) {
    domeArgU = domeArgU > 0.0f ? 1000.0f : (domeArgU < 0.0f ? -1000.0f : 0.0f);
  }
  const float level = k.dome.present ? hair_detail::DomeTurn(k.dome, domeArgU, v) : measured;
  const float pitched = hair_detail::SampleGrid(up ? k.up : k.down, hair_detail::kHalf, xs, y);
  const float bothU =
      hair_detail::SampleGrid(up ? k.turnUpU : k.turnDownU, hair_detail::kNu, x, y) - measured + level;
  const float bothV =
      hair_detail::SampleGrid(up ? k.turnUpV : k.turnDownV, hair_detail::kNu, x, y);
  outDu = sg * t * ((1.0f - p) * level + p * bothU);
  outDv = (1.0f - t) * p * pitched + t * p * bothV;
}

}  // namespace langrig
`);

fs.writeFileSync(OUT_PATH, chunks.join('\n') + '\n', 'utf8');
console.log(`[gen-hair-keyforms-hpp] Wrote ${OUT_PATH}`);
