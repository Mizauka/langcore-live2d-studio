#pragma once
// Hair & headwear keyform tables for 2.5D SkullSurface projection (LangRig v1 native C++20 engine).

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

inline constexpr float k_bangs_turn[143] = {
  2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 4.0f, 5.0f, 2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
  7.0f, 7.0f, 7.0f, 7.0f, 7.0f, 13.0f, 14.0f, 7.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f,
  11.0f, 11.0f, 11.0f, 11.0f, 11.0f, 22.0f, 23.0f, 12.0f, -2.0f, -2.0f, -2.0f, -2.0f, -2.0f,
  18.0f, 18.0f, 18.0f, 18.0f, 37.0f, 56.0f, 64.0f, 44.0f, 17.0f, -9.0f, -9.0f, -9.0f, -9.0f,
  33.0f, 33.0f, 33.0f, 33.0f, 59.0f, 76.0f, 82.0f, 61.0f, 29.0f, -3.0f, -3.0f, -3.0f, -3.0f,
  41.0f, 41.0f, 41.0f, 41.0f, 67.0f, 82.0f, 83.0f, 62.0f, 29.0f, -3.0f, -3.0f, -3.0f, -3.0f,
  46.0f, 46.0f, 46.0f, 46.0f, 64.0f, 76.0f, 75.0f, 56.0f, 26.0f, -3.0f, -3.0f, -3.0f, -3.0f,
  49.0f, 49.0f, 49.0f, 49.0f, 59.0f, 66.0f, 62.0f, 46.0f, 23.0f, -3.0f, -3.0f, -3.0f, -3.0f,
  55.0f, 55.0f, 55.0f, 55.0f, 55.0f, 55.0f, 55.0f, 36.0f, 18.0f, 18.0f, 18.0f, 18.0f, 18.0f,
  55.0f, 55.0f, 55.0f, 55.0f, 55.0f, 55.0f, 55.0f, 36.0f, 18.0f, 18.0f, 18.0f, 18.0f, 18.0f,
  55.0f, 55.0f, 55.0f, 55.0f, 55.0f, 55.0f, 55.0f, 36.0f, 18.0f, 18.0f, 18.0f, 18.0f, 18.0f,
};
inline constexpr float k_bangs_up[77] = {
  -1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
  -3.0f, -1.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f,
  -4.0f, -1.0f, 6.0f, 6.0f, 6.0f, 6.0f, 6.0f,
  -19.0f, -13.0f, -2.0f, 12.0f, 12.0f, 12.0f, 12.0f,
  -30.0f, -22.0f, -7.0f, 11.0f, 11.0f, 11.0f, 11.0f,
  -31.0f, -24.0f, -8.0f, 9.0f, 9.0f, 9.0f, 9.0f,
  -29.0f, -24.0f, -10.0f, 4.0f, 4.0f, 4.0f, 4.0f,
  -24.0f, -21.0f, -13.0f, -2.0f, -2.0f, -2.0f, -2.0f,
  -18.0f, -18.0f, -13.0f, -13.0f, -13.0f, -13.0f, -13.0f,
  -18.0f, -18.0f, -13.0f, -13.0f, -13.0f, -13.0f, -13.0f,
  -18.0f, -18.0f, -13.0f, -13.0f, -13.0f, -13.0f, -13.0f,
};
inline constexpr float k_bangs_down[77] = {
  31.0f, 29.0f, 27.0f, 27.0f, 27.0f, 27.0f, 27.0f,
  31.0f, 29.0f, 27.0f, 27.0f, 27.0f, 27.0f, 27.0f,
  31.0f, 29.0f, 27.0f, 27.0f, 27.0f, 27.0f, 27.0f,
  36.0f, 34.0f, 30.0f, 26.0f, 26.0f, 26.0f, 26.0f,
  40.0f, 37.0f, 31.0f, 26.0f, 26.0f, 26.0f, 26.0f,
  41.0f, 37.0f, 31.0f, 25.0f, 25.0f, 25.0f, 25.0f,
  38.0f, 35.0f, 29.0f, 24.0f, 24.0f, 24.0f, 24.0f,
  31.0f, 30.0f, 25.0f, 21.0f, 21.0f, 21.0f, 21.0f,
  23.0f, 23.0f, 21.0f, 21.0f, 21.0f, 21.0f, 21.0f,
  23.0f, 23.0f, 21.0f, 21.0f, 21.0f, 21.0f, 21.0f,
  23.0f, 23.0f, 21.0f, 21.0f, 21.0f, 21.0f, 21.0f,
};
inline constexpr float k_bangs_turnUpU[143] = {
  -50.0f, -50.0f, -50.0f, -50.0f, -50.0f, -43.0f, -38.0f, -35.0f, -34.0f, -34.0f, -34.0f, -34.0f, -34.0f,
  -46.0f, -46.0f, -46.0f, -46.0f, -46.0f, -34.0f, -28.0f, -30.0f, -35.0f, -35.0f, -35.0f, -35.0f, -35.0f,
  -41.0f, -41.0f, -41.0f, -41.0f, -41.0f, -25.0f, -19.0f, -25.0f, -35.0f, -35.0f, -35.0f, -35.0f, -35.0f,
  -30.0f, -30.0f, -30.0f, -30.0f, -8.0f, 17.0f, 27.0f, 9.0f, -15.0f, -38.0f, -38.0f, -38.0f, -38.0f,
  -5.0f, -5.0f, -5.0f, -5.0f, 22.0f, 43.0f, 48.0f, 28.0f, -2.0f, -31.0f, -31.0f, -31.0f, -31.0f,
  16.0f, 16.0f, 16.0f, 16.0f, 39.0f, 53.0f, 54.0f, 34.0f, 2.0f, -28.0f, -28.0f, -28.0f, -28.0f,
  30.0f, 30.0f, 30.0f, 30.0f, 46.0f, 55.0f, 53.0f, 34.0f, 5.0f, -23.0f, -23.0f, -23.0f, -23.0f,
  43.0f, 43.0f, 43.0f, 43.0f, 49.0f, 53.0f, 48.0f, 32.0f, 9.0f, -17.0f, -17.0f, -17.0f, -17.0f,
  54.0f, 54.0f, 54.0f, 54.0f, 54.0f, 51.0f, 51.0f, 29.0f, 11.0f, 11.0f, 11.0f, 11.0f, 11.0f,
  54.0f, 54.0f, 54.0f, 54.0f, 54.0f, 51.0f, 51.0f, 29.0f, 11.0f, 11.0f, 11.0f, 11.0f, 11.0f,
  54.0f, 54.0f, 54.0f, 54.0f, 54.0f, 51.0f, 51.0f, 29.0f, 11.0f, 11.0f, 11.0f, 11.0f, 11.0f,
};
inline constexpr float k_bangs_turnUpV[143] = {
  25.0f, 25.0f, 25.0f, 25.0f, 25.0f, 13.0f, 4.0f, 4.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f,
  25.0f, 25.0f, 25.0f, 25.0f, 25.0f, 13.0f, 4.0f, 4.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f,
  25.0f, 25.0f, 25.0f, 25.0f, 25.0f, 13.0f, 4.0f, 4.0f, 10.0f, 10.0f, 10.0f, 10.0f, 10.0f,
  30.0f, 30.0f, 30.0f, 30.0f, 11.0f, -6.0f, -15.0f, -9.0f, 1.0f, 12.0f, 12.0f, 12.0f, 12.0f,
  23.0f, 23.0f, 23.0f, 23.0f, -1.0f, -20.0f, -27.0f, -18.0f, -6.0f, 7.0f, 7.0f, 7.0f, 7.0f,
  20.0f, 20.0f, 20.0f, 20.0f, -5.0f, -25.0f, -30.0f, -24.0f, -13.0f, -1.0f, -1.0f, -1.0f, -1.0f,
  15.0f, 15.0f, 15.0f, 15.0f, -6.0f, -24.0f, -31.0f, -28.0f, -20.0f, -10.0f, -10.0f, -10.0f, -10.0f,
  9.0f, 9.0f, 9.0f, 9.0f, -7.0f, -21.0f, -28.0f, -29.0f, -25.0f, -19.0f, -19.0f, -19.0f, -19.0f,
  -8.0f, -8.0f, -8.0f, -8.0f, -8.0f, -18.0f, -18.0f, -28.0f, -28.0f, -28.0f, -28.0f, -28.0f, -28.0f,
  -8.0f, -8.0f, -8.0f, -8.0f, -8.0f, -18.0f, -18.0f, -28.0f, -28.0f, -28.0f, -28.0f, -28.0f, -28.0f,
  -8.0f, -8.0f, -8.0f, -8.0f, -8.0f, -18.0f, -18.0f, -28.0f, -28.0f, -28.0f, -28.0f, -28.0f, -28.0f,
};
inline constexpr float k_bangs_turnDownU[143] = {
  8.0f, 8.0f, 8.0f, 8.0f, 8.0f, 12.0f, 13.0f, 11.0f, 8.0f, 8.0f, 8.0f, 8.0f, 8.0f,
  12.0f, 12.0f, 12.0f, 12.0f, 12.0f, 20.0f, 23.0f, 16.0f, 7.0f, 7.0f, 7.0f, 7.0f, 7.0f,
  17.0f, 17.0f, 17.0f, 17.0f, 17.0f, 29.0f, 32.0f, 21.0f, 7.0f, 7.0f, 7.0f, 7.0f, 7.0f,
  20.0f, 20.0f, 20.0f, 20.0f, 41.0f, 64.0f, 72.0f, 51.0f, 23.0f, -2.0f, -2.0f, -2.0f, -2.0f,
  35.0f, 35.0f, 35.0f, 35.0f, 63.0f, 84.0f, 88.0f, 67.0f, 34.0f, 2.0f, 2.0f, 2.0f, 2.0f,
  44.0f, 44.0f, 44.0f, 44.0f, 71.0f, 88.0f, 89.0f, 68.0f, 35.0f, 3.0f, 3.0f, 3.0f, 3.0f,
  49.0f, 49.0f, 49.0f, 49.0f, 69.0f, 81.0f, 80.0f, 62.0f, 32.0f, 2.0f, 2.0f, 2.0f, 2.0f,
  52.0f, 52.0f, 52.0f, 52.0f, 63.0f, 69.0f, 66.0f, 51.0f, 27.0f, 2.0f, 2.0f, 2.0f, 2.0f,
  57.0f, 57.0f, 57.0f, 57.0f, 57.0f, 57.0f, 57.0f, 39.0f, 21.0f, 21.0f, 21.0f, 21.0f, 21.0f,
  57.0f, 57.0f, 57.0f, 57.0f, 57.0f, 57.0f, 57.0f, 39.0f, 21.0f, 21.0f, 21.0f, 21.0f, 21.0f,
  57.0f, 57.0f, 57.0f, 57.0f, 57.0f, 57.0f, 57.0f, 39.0f, 21.0f, 21.0f, 21.0f, 21.0f, 21.0f,
};
inline constexpr float k_bangs_turnDownV[143] = {
  40.0f, 40.0f, 40.0f, 40.0f, 40.0f, 38.0f, 35.0f, 30.0f, 24.0f, 24.0f, 24.0f, 24.0f, 24.0f,
  40.0f, 40.0f, 40.0f, 40.0f, 40.0f, 38.0f, 35.0f, 30.0f, 24.0f, 24.0f, 24.0f, 24.0f, 24.0f,
  40.0f, 40.0f, 40.0f, 40.0f, 40.0f, 38.0f, 35.0f, 30.0f, 24.0f, 24.0f, 24.0f, 24.0f, 24.0f,
  42.0f, 42.0f, 42.0f, 42.0f, 41.0f, 40.0f, 34.0f, 27.0f, 21.0f, 16.0f, 16.0f, 16.0f, 16.0f,
  41.0f, 41.0f, 41.0f, 41.0f, 42.0f, 42.0f, 33.0f, 24.0f, 18.0f, 14.0f, 14.0f, 14.0f, 14.0f,
  40.0f, 40.0f, 40.0f, 40.0f, 42.0f, 42.0f, 34.0f, 23.0f, 18.0f, 13.0f, 13.0f, 13.0f, 13.0f,
  38.0f, 38.0f, 38.0f, 38.0f, 39.0f, 38.0f, 33.0f, 24.0f, 17.0f, 11.0f, 11.0f, 11.0f, 11.0f,
  34.0f, 34.0f, 34.0f, 34.0f, 33.0f, 32.0f, 27.0f, 21.0f, 14.0f, 8.0f, 8.0f, 8.0f, 8.0f,
  28.0f, 28.0f, 28.0f, 28.0f, 28.0f, 25.0f, 25.0f, 16.0f, 11.0f, 11.0f, 11.0f, 11.0f, 11.0f,
  28.0f, 28.0f, 28.0f, 28.0f, 28.0f, 25.0f, 25.0f, 16.0f, 11.0f, 11.0f, 11.0f, 11.0f, 11.0f,
  28.0f, 28.0f, 28.0f, 28.0f, 28.0f, 25.0f, 25.0f, 16.0f, 11.0f, 11.0f, 11.0f, 11.0f, 11.0f,
};
inline constexpr float k_bangs_domeProfile[41] = { 0.346f, 0.376f, 0.406f, 0.436f, 0.465f, 0.492f, 0.516f, 0.536f, 0.553f, 0.567f, 0.578f, 0.587f, 0.594f, 0.6f, 0.603f, 0.605f, 0.605f, 0.603f, 0.6f, 0.596f, 0.59f, 0.583f, 0.574f, 0.563f, 0.551f, 0.538f, 0.523f, 0.506f, 0.487f, 0.467f, 0.444f, 0.419f, 0.392f, 0.362f, 0.328f, 0.292f, 0.252f, 0.21f, 0.168f, 0.125f, 0.083f };
inline constexpr float k_side_turn[143] = {
  15.0f, 15.0f, 15.0f, 15.0f, 15.0f, 15.0f, 10.0f, 5.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
  15.0f, 15.0f, 15.0f, 15.0f, 15.0f, 15.0f, 10.0f, 5.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
  22.0f, 22.0f, 22.0f, 22.0f, 30.0f, 34.0f, 26.0f, 18.0f, 9.0f, 0.0f, 0.0f, 0.0f, 0.0f,
  32.0f, 32.0f, 32.0f, 32.0f, 47.0f, 47.0f, 36.0f, 26.0f, 19.0f, 5.0f, 5.0f, 5.0f, 5.0f,
  22.0f, 22.0f, 22.0f, 39.0f, 56.0f, 51.0f, 51.0f, 29.0f, 23.0f, 9.0f, -5.0f, -5.0f, -5.0f,
  25.0f, 25.0f, 25.0f, 45.0f, 58.0f, 55.0f, 55.0f, 33.0f, 23.0f, 11.0f, -4.0f, -4.0f, -4.0f,
  27.0f, 27.0f, 27.0f, 46.0f, 62.0f, 59.0f, 59.0f, 36.0f, 26.0f, 10.0f, -8.0f, -8.0f, -8.0f,
  28.0f, 28.0f, 28.0f, 41.0f, 56.0f, 58.0f, 58.0f, 32.0f, 15.0f, 0.0f, -14.0f, -14.0f, -14.0f,
  41.0f, 41.0f, 41.0f, 41.0f, 50.0f, 54.0f, 54.0f, 23.0f, 4.0f, -9.0f, -9.0f, -9.0f, -9.0f,
  44.0f, 44.0f, 44.0f, 44.0f, 50.0f, 50.0f, 50.0f, 18.0f, 1.0f, -13.0f, -13.0f, -13.0f, -13.0f,
  47.0f, 47.0f, 47.0f, 47.0f, 49.0f, 46.0f, 46.0f, 16.0f, 1.0f, -15.0f, -15.0f, -15.0f, -15.0f,
};
inline constexpr float k_side_up[77] = {
  -5.0f, -4.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f,
  -5.0f, -4.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f,
  -5.0f, -5.0f, -2.0f, 3.0f, 3.0f, 3.0f, 3.0f,
  0.0f, -1.0f, -5.0f, 2.0f, 2.0f, 2.0f, 2.0f,
  1.0f, 1.0f, -7.0f, 0.0f, 8.0f, 8.0f, 8.0f,
  -4.0f, -4.0f, -8.0f, -3.0f, 7.0f, 7.0f, 7.0f,
  -10.0f, -10.0f, -13.0f, -4.0f, 6.0f, 6.0f, 6.0f,
  -11.0f, -11.0f, -7.0f, 0.0f, 6.0f, 6.0f, 6.0f,
  -10.0f, -10.0f, -2.0f, 1.0f, 1.0f, 1.0f, 1.0f,
  -11.0f, -11.0f, -7.0f, -2.0f, -2.0f, -2.0f, -2.0f,
  -13.0f, -13.0f, -11.0f, -7.0f, -7.0f, -7.0f, -7.0f,
};
inline constexpr float k_side_down[77] = {
  36.0f, 35.0f, 34.0f, 34.0f, 34.0f, 34.0f, 34.0f,
  36.0f, 35.0f, 34.0f, 34.0f, 34.0f, 34.0f, 34.0f,
  33.0f, 34.0f, 33.0f, 30.0f, 30.0f, 30.0f, 30.0f,
  24.0f, 27.0f, 33.0f, 27.0f, 27.0f, 27.0f, 27.0f,
  17.0f, 17.0f, 29.0f, 24.0f, 17.0f, 17.0f, 17.0f,
  15.0f, 15.0f, 22.0f, 21.0f, 12.0f, 12.0f, 12.0f,
  18.0f, 18.0f, 24.0f, 16.0f, 4.0f, 4.0f, 4.0f,
  15.0f, 15.0f, 10.0f, 1.0f, -5.0f, -5.0f, -5.0f,
  10.0f, 10.0f, 1.0f, -6.0f, -6.0f, -6.0f, -6.0f,
  7.0f, 7.0f, 2.0f, -8.0f, -8.0f, -8.0f, -8.0f,
  3.0f, 3.0f, -2.0f, -10.0f, -10.0f, -10.0f, -10.0f,
};
inline constexpr float k_side_turnUpU[143] = {
  -37.0f, -37.0f, -37.0f, -37.0f, -37.0f, -37.0f, -39.0f, -42.0f, -45.0f, -45.0f, -45.0f, -45.0f, -45.0f,
  -37.0f, -37.0f, -37.0f, -37.0f, -37.0f, -37.0f, -39.0f, -42.0f, -45.0f, -45.0f, -45.0f, -45.0f, -45.0f,
  -20.0f, -20.0f, -20.0f, -20.0f, -16.0f, -14.0f, -19.0f, -26.0f, -31.0f, -38.0f, -38.0f, -38.0f, -38.0f,
  -4.0f, -4.0f, -4.0f, -4.0f, 7.0f, 4.0f, -5.0f, -13.0f, -18.0f, -29.0f, -29.0f, -29.0f, -29.0f,
  -3.0f, -3.0f, -3.0f, 10.0f, 23.0f, 16.0f, 16.0f, -4.0f, -10.0f, -22.0f, -34.0f, -34.0f, -34.0f,
  7.0f, 7.0f, 7.0f, 23.0f, 33.0f, 28.0f, 28.0f, 6.0f, -4.0f, -16.0f, -29.0f, -29.0f, -29.0f,
  14.0f, 14.0f, 14.0f, 30.0f, 45.0f, 39.0f, 39.0f, 15.0f, 5.0f, -10.0f, -27.0f, -27.0f, -27.0f,
  19.0f, 19.0f, 19.0f, 29.0f, 43.0f, 44.0f, 44.0f, 17.0f, 2.0f, -13.0f, -27.0f, -27.0f, -27.0f,
  32.0f, 32.0f, 32.0f, 32.0f, 40.0f, 45.0f, 45.0f, 14.0f, -4.0f, -16.0f, -16.0f, -16.0f, -16.0f,
  41.0f, 41.0f, 41.0f, 41.0f, 46.0f, 46.0f, 46.0f, 13.0f, -3.0f, -16.0f, -16.0f, -16.0f, -16.0f,
  50.0f, 50.0f, 50.0f, 50.0f, 52.0f, 48.0f, 48.0f, 16.0f, 1.0f, -14.0f, -14.0f, -14.0f, -14.0f,
};
inline constexpr float k_side_turnUpV[143] = {
  26.0f, 26.0f, 26.0f, 26.0f, 26.0f, 14.0f, 8.0f, 3.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
  26.0f, 26.0f, 26.0f, 26.0f, 26.0f, 14.0f, 8.0f, 3.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
  35.0f, 35.0f, 35.0f, 35.0f, 18.0f, 6.0f, 4.0f, 2.0f, -1.0f, -5.0f, -5.0f, -5.0f, -5.0f,
  30.0f, 30.0f, 30.0f, 30.0f, 8.0f, 4.0f, 5.0f, 4.0f, -4.0f, -8.0f, -8.0f, -8.0f, -8.0f,
  48.0f, 48.0f, 48.0f, 23.0f, 0.0f, 2.0f, 2.0f, 4.0f, -7.0f, -13.0f, -19.0f, -19.0f, -19.0f,
  45.0f, 45.0f, 45.0f, 18.0f, -5.0f, -6.0f, -6.0f, -3.0f, -10.0f, -19.0f, -23.0f, -23.0f, -23.0f,
  41.0f, 41.0f, 41.0f, 15.0f, -12.0f, -14.0f, -14.0f, -12.0f, -20.0f, -21.0f, -21.0f, -21.0f, -21.0f,
  34.0f, 34.0f, 34.0f, 13.0f, -7.0f, -16.0f, -16.0f, -13.0f, -10.0f, -9.0f, -13.0f, -13.0f, -13.0f,
  10.0f, 10.0f, 10.0f, 10.0f, -2.0f, -13.0f, -13.0f, -10.0f, 0.0f, -1.0f, -1.0f, -1.0f, -1.0f,
  5.0f, 5.0f, 5.0f, 5.0f, -5.0f, -12.0f, -12.0f, -10.0f, -5.0f, -2.0f, -2.0f, -2.0f, -2.0f,
  2.0f, 2.0f, 2.0f, 2.0f, -4.0f, -9.0f, -9.0f, -12.0f, -10.0f, -5.0f, -5.0f, -5.0f, -5.0f,
};
inline constexpr float k_side_turnDownU[143] = {
  22.0f, 22.0f, 22.0f, 22.0f, 22.0f, 25.0f, 21.0f, 16.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f,
  22.0f, 22.0f, 22.0f, 22.0f, 22.0f, 25.0f, 21.0f, 16.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f,
  27.0f, 27.0f, 27.0f, 27.0f, 39.0f, 47.0f, 38.0f, 29.0f, 18.0f, 6.0f, 6.0f, 6.0f, 6.0f,
  36.0f, 36.0f, 36.0f, 36.0f, 57.0f, 62.0f, 51.0f, 38.0f, 27.0f, 10.0f, 10.0f, 10.0f, 10.0f,
  21.0f, 21.0f, 21.0f, 44.0f, 68.0f, 67.0f, 67.0f, 40.0f, 30.0f, 14.0f, -2.0f, -2.0f, -2.0f,
  25.0f, 25.0f, 25.0f, 49.0f, 70.0f, 69.0f, 69.0f, 42.0f, 29.0f, 16.0f, -1.0f, -1.0f, -1.0f,
  27.0f, 27.0f, 27.0f, 49.0f, 71.0f, 70.0f, 70.0f, 43.0f, 31.0f, 16.0f, -3.0f, -3.0f, -3.0f,
  30.0f, 30.0f, 30.0f, 45.0f, 63.0f, 66.0f, 66.0f, 38.0f, 20.0f, 6.0f, -9.0f, -9.0f, -9.0f,
  46.0f, 46.0f, 46.0f, 46.0f, 56.0f, 61.0f, 61.0f, 30.0f, 10.0f, -3.0f, -3.0f, -3.0f, -3.0f,
  52.0f, 52.0f, 52.0f, 52.0f, 58.0f, 58.0f, 58.0f, 25.0f, 8.0f, -6.0f, -6.0f, -6.0f, -6.0f,
  56.0f, 56.0f, 56.0f, 56.0f, 58.0f, 55.0f, 55.0f, 24.0f, 9.0f, -7.0f, -7.0f, -7.0f, -7.0f,
};
inline constexpr float k_side_turnDownV[143] = {
  38.0f, 38.0f, 38.0f, 38.0f, 38.0f, 40.0f, 39.0f, 37.0f, 35.0f, 35.0f, 35.0f, 35.0f, 35.0f,
  38.0f, 38.0f, 38.0f, 38.0f, 38.0f, 40.0f, 39.0f, 37.0f, 35.0f, 35.0f, 35.0f, 35.0f, 35.0f,
  34.0f, 34.0f, 34.0f, 34.0f, 40.0f, 42.0f, 38.0f, 32.0f, 28.0f, 26.0f, 26.0f, 26.0f, 26.0f,
  32.0f, 32.0f, 32.0f, 32.0f, 42.0f, 37.0f, 30.0f, 24.0f, 24.0f, 19.0f, 19.0f, 19.0f, 19.0f,
  20.0f, 20.0f, 20.0f, 31.0f, 41.0f, 30.0f, 30.0f, 14.0f, 16.0f, 13.0f, 8.0f, 8.0f, 8.0f,
  16.0f, 16.0f, 16.0f, 30.0f, 36.0f, 27.0f, 27.0f, 11.0f, 9.0f, 5.0f, -2.0f, -2.0f, -2.0f,
  12.0f, 12.0f, 12.0f, 26.0f, 36.0f, 28.0f, 28.0f, 13.0f, 9.0f, -4.0f, -13.0f, -13.0f, -13.0f,
  9.0f, 9.0f, 9.0f, 16.0f, 24.0f, 25.0f, 25.0f, 12.0f, -1.0f, -16.0f, -24.0f, -24.0f, -24.0f,
  12.0f, 12.0f, 12.0f, 12.0f, 17.0f, 20.0f, 20.0f, 9.0f, -7.0f, -21.0f, -21.0f, -21.0f, -21.0f,
  11.0f, 11.0f, 11.0f, 11.0f, 16.0f, 16.0f, 16.0f, 7.0f, -5.0f, -22.0f, -22.0f, -22.0f, -22.0f,
  9.0f, 9.0f, 9.0f, 9.0f, 10.0f, 10.0f, 10.0f, 2.0f, -9.0f, -24.0f, -24.0f, -24.0f, -24.0f,
};
inline constexpr float k_back_turn[143] = {
  -24.0f, -29.0f, -40.0f, -40.0f, -40.0f, -40.0f, -39.0f, -39.0f, -39.0f, -39.0f, -39.0f, -30.0f, -25.0f,
  -24.0f, -24.0f, -24.0f, -24.0f, -22.0f, -22.0f, -24.0f, -29.0f, -34.0f, -36.0f, -36.0f, -29.0f, -25.0f,
  -21.0f, -18.0f, -12.0f, -12.0f, -2.0f, -7.0f, -18.0f, -24.0f, -31.0f, -36.0f, -36.0f, -19.0f, -11.0f,
  -22.0f, -16.0f, -19.0f, -6.0f, 8.0f, -12.0f, -33.0f, -33.0f, -34.0f, -39.0f, -45.0f, -18.0f, -8.0f,
  -22.0f, -17.0f, -18.0f, -5.0f, 3.0f, -27.0f, -50.0f, -40.0f, -37.0f, -42.0f, -50.0f, -19.0f, -7.0f,
  -20.0f, -15.0f, -18.0f, -7.0f, -4.0f, -32.0f, -53.0f, -42.0f, -40.0f, -47.0f, -55.0f, -19.0f, -4.0f,
  -26.0f, -20.0f, -18.0f, -8.0f, -7.0f, -32.0f, -54.0f, -46.0f, -45.0f, -52.0f, -61.0f, -17.0f, 0.0f,
  -28.0f, -21.0f, -17.0f, -7.0f, -10.0f, -35.0f, -58.0f, -52.0f, -50.0f, -58.0f, -66.0f, -40.0f, -32.0f,
  -25.0f, -19.0f, -14.0f, -5.0f, -14.0f, -41.0f, -63.0f, -59.0f, -56.0f, -62.0f, -70.0f, -53.0f, -48.0f,
  -16.0f, -13.0f, -11.0f, -7.0f, -23.0f, -51.0f, -69.0f, -67.0f, -63.0f, -65.0f, -71.0f, -70.0f, -73.0f,
  -5.0f, -9.0f, -9.0f, -16.0f, -37.0f, -65.0f, -78.0f, -75.0f, -72.0f, -70.0f, -71.0f, -67.0f, -65.0f,
};
inline constexpr float k_back_up[77] = {
  27.0f, 28.0f, 30.0f, 30.0f, 30.0f, 30.0f, 30.0f,
  24.0f, 24.0f, 26.0f, 27.0f, 27.0f, 27.0f, 27.0f,
  26.0f, 23.0f, 21.0f, 23.0f, 23.0f, 23.0f, 23.0f,
  36.0f, 30.0f, 17.0f, 20.0f, 24.0f, 24.0f, 24.0f,
  45.0f, 37.0f, 19.0f, 19.0f, 23.0f, 23.0f, 23.0f,
  46.0f, 39.0f, 21.0f, 20.0f, 24.0f, 24.0f, 24.0f,
  46.0f, 40.0f, 25.0f, 23.0f, 26.0f, 26.0f, 26.0f,
  47.0f, 42.0f, 31.0f, 29.0f, 30.0f, 30.0f, 30.0f,
  49.0f, 45.0f, 38.0f, 34.0f, 34.0f, 34.0f, 34.0f,
  52.0f, 49.0f, 42.0f, 38.0f, 36.0f, 35.0f, 35.0f,
  56.0f, 54.0f, 46.0f, 40.0f, 37.0f, 35.0f, 34.0f,
};
inline constexpr float k_back_down[77] = {
  16.0f, 16.0f, 17.0f, 17.0f, 17.0f, 17.0f, 17.0f,
  14.0f, 16.0f, 18.0f, 20.0f, 20.0f, 20.0f, 20.0f,
  10.0f, 16.0f, 20.0f, 20.0f, 20.0f, 20.0f, 20.0f,
  15.0f, 17.0f, 21.0f, 19.0f, 17.0f, 17.0f, 17.0f,
  17.0f, 14.0f, 18.0f, 17.0f, 15.0f, 15.0f, 15.0f,
  13.0f, 9.0f, 14.0f, 14.0f, 11.0f, 11.0f, 11.0f,
  7.0f, 3.0f, 8.0f, 10.0f, 7.0f, 7.0f, 7.0f,
  1.0f, -2.0f, 1.0f, 3.0f, 1.0f, 1.0f, 1.0f,
  -5.0f, -7.0f, -6.0f, -4.0f, -5.0f, -5.0f, -5.0f,
  -13.0f, -13.0f, -11.0f, -10.0f, -10.0f, -11.0f, -11.0f,
  -23.0f, -21.0f, -17.0f, -15.0f, -14.0f, -16.0f, -17.0f,
};
inline constexpr float k_back_turnUpU[143] = {
  16.0f, -14.0f, -74.0f, -74.0f, -74.0f, -74.0f, -73.0f, -72.0f, -70.0f, -70.0f, -70.0f, -63.0f, -59.0f,
  16.0f, -8.0f, -57.0f, -57.0f, -55.0f, -54.0f, -55.0f, -59.0f, -63.0f, -64.0f, -64.0f, -61.0f, -59.0f,
  16.0f, -4.0f, -42.0f, -42.0f, -33.0f, -37.0f, -47.0f, -52.0f, -57.0f, -61.0f, -61.0f, -60.0f, -59.0f,
  -19.0f, -24.0f, -47.0f, -34.0f, -20.0f, -39.0f, -59.0f, -59.0f, -59.0f, -62.0f, -67.0f, -49.0f, -43.0f,
  -35.0f, -34.0f, -43.0f, -31.0f, -23.0f, -51.0f, -73.0f, -63.0f, -59.0f, -64.0f, -70.0f, -44.0f, -35.0f,
  -40.0f, -37.0f, -40.0f, -30.0f, -27.0f, -53.0f, -73.0f, -63.0f, -60.0f, -66.0f, -74.0f, -37.0f, -23.0f,
  -42.0f, -37.0f, -37.0f, -28.0f, -27.0f, -51.0f, -72.0f, -64.0f, -62.0f, -70.0f, -77.0f, -42.0f, -28.0f,
  -39.0f, -34.0f, -33.0f, -24.0f, -26.0f, -51.0f, -74.0f, -68.0f, -65.0f, -73.0f, -81.0f, -55.0f, -46.0f,
  -34.0f, -29.0f, -28.0f, -19.0f, -28.0f, -54.0f, -76.0f, -73.0f, -69.0f, -74.0f, -82.0f, -62.0f, -56.0f,
  -18.0f, -18.0f, -22.0f, -18.0f, -33.0f, -62.0f, -80.0f, -78.0f, -73.0f, -75.0f, -81.0f, -84.0f, -88.0f,
  -1.0f, -9.0f, -17.0f, -24.0f, -44.0f, -72.0f, -85.0f, -82.0f, -79.0f, -76.0f, -77.0f, -89.0f, -96.0f,
};
inline constexpr float k_back_turnUpV[143] = {
  38.0f, 38.0f, 38.0f, 38.0f, 38.0f, 34.0f, 31.0f, 31.0f, 31.0f, 31.0f, 31.0f, 31.0f, 31.0f,
  35.0f, 35.0f, 35.0f, 35.0f, 32.0f, 29.0f, 27.0f, 26.0f, 26.0f, 26.0f, 26.0f, 26.0f, 26.0f,
  30.0f, 30.0f, 30.0f, 30.0f, 25.0f, 26.0f, 29.0f, 24.0f, 20.0f, 21.0f, 21.0f, 21.0f, 21.0f,
  34.0f, 34.0f, 34.0f, 27.0f, 20.0f, 33.0f, 39.0f, 31.0f, 17.0f, 18.0f, 19.0f, 19.0f, 19.0f,
  33.0f, 33.0f, 33.0f, 26.0f, 22.0f, 41.0f, 48.0f, 38.0f, 18.0f, 16.0f, 18.0f, 18.0f, 18.0f,
  34.0f, 34.0f, 34.0f, 26.0f, 24.0f, 42.0f, 49.0f, 39.0f, 21.0f, 18.0f, 19.0f, 19.0f, 19.0f,
  36.0f, 36.0f, 36.0f, 29.0f, 27.0f, 43.0f, 48.0f, 40.0f, 25.0f, 21.0f, 21.0f, 21.0f, 21.0f,
  39.0f, 39.0f, 39.0f, 34.0f, 34.0f, 45.0f, 49.0f, 42.0f, 30.0f, 26.0f, 25.0f, 25.0f, 25.0f,
  42.0f, 42.0f, 42.0f, 40.0f, 41.0f, 48.0f, 51.0f, 45.0f, 36.0f, 30.0f, 28.0f, 28.0f, 28.0f,
  45.0f, 45.0f, 44.0f, 44.0f, 47.0f, 52.0f, 55.0f, 49.0f, 40.0f, 33.0f, 29.0f, 26.0f, 26.0f,
  44.0f, 44.0f, 45.0f, 47.0f, 51.0f, 58.0f, 59.0f, 54.0f, 44.0f, 35.0f, 30.0f, 26.0f, 23.0f,
};
inline constexpr float k_back_turnDownU[143] = {
  1.0f, -5.0f, -17.0f, -17.0f, -17.0f, -18.0f, -16.0f, -16.0f, -16.0f, -16.0f, -16.0f, -22.0f, -25.0f,
  1.0f, 0.0f, -3.0f, -3.0f, -2.0f, -4.0f, -7.0f, -10.0f, -14.0f, -15.0f, -15.0f, -22.0f, -25.0f,
  1.0f, 3.0f, 7.0f, 7.0f, 16.0f, 8.0f, -6.0f, -9.0f, -13.0f, -16.0f, -16.0f, -22.0f, -25.0f,
  -2.0f, 2.0f, -2.0f, 11.0f, 26.0f, 5.0f, -18.0f, -17.0f, -18.0f, -21.0f, -27.0f, -19.0f, -17.0f,
  -3.0f, 1.0f, -3.0f, 10.0f, 20.0f, -10.0f, -33.0f, -23.0f, -21.0f, -27.0f, -34.0f, -13.0f, -6.0f,
  -6.0f, -1.0f, -4.0f, 8.0f, 12.0f, -15.0f, -37.0f, -27.0f, -26.0f, -33.0f, -42.0f, -12.0f, -1.0f,
  -11.0f, -6.0f, -5.0f, 6.0f, 7.0f, -17.0f, -39.0f, -32.0f, -31.0f, -40.0f, -49.0f, -10.0f, 5.0f,
  -14.0f, -7.0f, -4.0f, 6.0f, 4.0f, -21.0f, -44.0f, -39.0f, -38.0f, -47.0f, -56.0f, -30.0f, -21.0f,
  -13.0f, -6.0f, -2.0f, 7.0f, -1.0f, -28.0f, -51.0f, -48.0f, -45.0f, -52.0f, -61.0f, -46.0f, -44.0f,
  -6.0f, -3.0f, 1.0f, 5.0f, -11.0f, -40.0f, -58.0f, -57.0f, -54.0f, -57.0f, -64.0f, -56.0f, -56.0f,
  1.0f, -1.0f, 1.0f, -7.0f, -27.0f, -55.0f, -68.0f, -67.0f, -65.0f, -64.0f, -66.0f, -52.0f, -46.0f,
};
inline constexpr float k_back_turnDownV[143] = {
  18.0f, 18.0f, 18.0f, 18.0f, 18.0f, 17.0f, 17.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f,
  21.0f, 21.0f, 21.0f, 21.0f, 20.0f, 19.0f, 17.0f, 17.0f, 17.0f, 16.0f, 16.0f, 16.0f, 16.0f,
  21.0f, 21.0f, 21.0f, 21.0f, 23.0f, 20.0f, 14.0f, 16.0f, 18.0f, 16.0f, 16.0f, 16.0f, 16.0f,
  16.0f, 16.0f, 16.0f, 19.0f, 23.0f, 20.0f, 18.0f, 17.0f, 19.0f, 15.0f, 13.0f, 13.0f, 13.0f,
  15.0f, 15.0f, 15.0f, 18.0f, 22.0f, 18.0f, 19.0f, 14.0f, 16.0f, 14.0f, 11.0f, 11.0f, 11.0f,
  15.0f, 15.0f, 15.0f, 19.0f, 20.0f, 14.0f, 16.0f, 10.0f, 12.0f, 11.0f, 8.0f, 8.0f, 8.0f,
  14.0f, 14.0f, 14.0f, 17.0f, 16.0f, 10.0f, 11.0f, 5.0f, 7.0f, 7.0f, 4.0f, 4.0f, 4.0f,
  11.0f, 11.0f, 11.0f, 13.0f, 10.0f, 5.0f, 6.0f, 1.0f, 1.0f, 1.0f, -1.0f, -1.0f, -1.0f,
  7.0f, 7.0f, 7.0f, 8.0f, 4.0f, 1.0f, 1.0f, -3.0f, -5.0f, -4.0f, -6.0f, -6.0f, -6.0f,
  1.0f, 1.0f, 2.0f, 2.0f, -1.0f, -4.0f, -6.0f, -8.0f, -9.0f, -9.0f, -11.0f, -14.0f, -14.0f,
  -1.0f, -2.0f, -2.0f, -3.0f, -7.0f, -13.0f, -16.0f, -16.0f, -13.0f, -13.0f, -15.0f, -18.0f, -21.0f,
};
inline constexpr float k_headwear_turn[143] = {
  -11.0f, -11.0f, -11.0f, -11.0f, -11.0f, -11.0f, -15.0f, -21.0f, -21.0f, -21.0f, -21.0f, -21.0f, -21.0f,
  -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -5.0f, -10.0f, -19.0f, -27.0f, -37.0f, -37.0f, -37.0f, -37.0f,
  -2.0f, -2.0f, -2.0f, 2.0f, 4.0f, 5.0f, -2.0f, -12.0f, -24.0f, -38.0f, -52.0f, -52.0f, -52.0f,
  0.0f, 0.0f, 0.0f, 6.0f, 14.0f, 13.0f, 13.0f, -6.0f, -20.0f, -39.0f, -55.0f, -55.0f, -55.0f,
  2.0f, 2.0f, 2.0f, 10.0f, 16.0f, 16.0f, 16.0f, -21.0f, -21.0f, -40.0f, -58.0f, -58.0f, -58.0f,
  6.0f, 6.0f, 6.0f, 11.0f, 11.0f, 11.0f, -24.0f, -24.0f, -24.0f, -42.0f, -60.0f, -60.0f, -60.0f,
  12.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f, -44.0f, -44.0f, -44.0f, -44.0f, -44.0f, -44.0f,
  12.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f, -44.0f, -44.0f, -44.0f, -44.0f, -44.0f, -44.0f,
  12.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f, -44.0f, -44.0f, -44.0f, -44.0f, -44.0f, -44.0f,
  12.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f, -44.0f, -44.0f, -44.0f, -44.0f, -44.0f, -44.0f,
  12.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f, 12.0f, -44.0f, -44.0f, -44.0f, -44.0f, -44.0f, -44.0f,
};
inline constexpr float k_headwear_up[77] = {
  22.0f, 23.0f, 23.0f, 23.0f, 23.0f, 23.0f, 23.0f,
  18.0f, 21.0f, 25.0f, 30.0f, 30.0f, 30.0f, 30.0f,
  15.0f, 17.0f, 22.0f, 28.0f, 33.0f, 33.0f, 33.0f,
  14.0f, 14.0f, 19.0f, 26.0f, 31.0f, 31.0f, 31.0f,
  17.0f, 17.0f, 17.0f, 23.0f, 29.0f, 29.0f, 29.0f,
  17.0f, 17.0f, 17.0f, 21.0f, 26.0f, 26.0f, 26.0f,
  19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f,
  19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f,
  19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f,
  19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f,
  19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f,
};
inline constexpr float k_headwear_down[77] = {
  7.0f, 7.0f, 7.0f, 7.0f, 7.0f, 7.0f, 7.0f,
  12.0f, 12.0f, 10.0f, 7.0f, 7.0f, 7.0f, 7.0f,
  19.0f, 18.0f, 12.0f, 6.0f, 0.0f, 0.0f, 0.0f,
  21.0f, 21.0f, 16.0f, 6.0f, -4.0f, -4.0f, -4.0f,
  15.0f, 15.0f, 15.0f, 4.0f, -9.0f, -9.0f, -9.0f,
  9.0f, 9.0f, 9.0f, -1.0f, -13.0f, -13.0f, -13.0f,
  -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f,
  -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f,
  -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f,
  -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f,
  -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f, -6.0f,
};
inline constexpr float k_headwear_turnUpU[143] = {
  -78.0f, -78.0f, -78.0f, -78.0f, -78.0f, -78.0f, -83.0f, -89.0f, -89.0f, -89.0f, -89.0f, -89.0f, -89.0f,
  -59.0f, -59.0f, -59.0f, -59.0f, -60.0f, -63.0f, -69.0f, -77.0f, -83.0f, -91.0f, -91.0f, -91.0f, -91.0f,
  -50.0f, -50.0f, -50.0f, -47.0f, -44.0f, -45.0f, -52.0f, -62.0f, -72.0f, -84.0f, -97.0f, -97.0f, -97.0f,
  -40.0f, -40.0f, -40.0f, -34.0f, -26.0f, -28.0f, -28.0f, -47.0f, -60.0f, -77.0f, -92.0f, -92.0f, -92.0f,
  -29.0f, -29.0f, -29.0f, -20.0f, -15.0f, -15.0f, -15.0f, -52.0f, -52.0f, -70.0f, -87.0f, -87.0f, -87.0f,
  -17.0f, -17.0f, -17.0f, -11.0f, -11.0f, -11.0f, -46.0f, -46.0f, -46.0f, -64.0f, -81.0f, -81.0f, -81.0f,
  -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -57.0f, -57.0f, -57.0f, -57.0f, -57.0f, -57.0f,
  -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -57.0f, -57.0f, -57.0f, -57.0f, -57.0f, -57.0f,
  -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -57.0f, -57.0f, -57.0f, -57.0f, -57.0f, -57.0f,
  -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -57.0f, -57.0f, -57.0f, -57.0f, -57.0f, -57.0f,
  -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -2.0f, -57.0f, -57.0f, -57.0f, -57.0f, -57.0f, -57.0f,
};
inline constexpr float k_headwear_turnUpV[143] = {
  39.0f, 39.0f, 39.0f, 39.0f, 39.0f, 39.0f, 35.0f, 34.0f, 34.0f, 34.0f, 34.0f, 34.0f, 34.0f,
  49.0f, 49.0f, 49.0f, 49.0f, 40.0f, 33.0f, 28.0f, 29.0f, 33.0f, 37.0f, 37.0f, 37.0f, 37.0f,
  55.0f, 55.0f, 55.0f, 45.0f, 34.0f, 25.0f, 22.0f, 24.0f, 29.0f, 33.0f, 38.0f, 38.0f, 38.0f,
  51.0f, 51.0f, 51.0f, 40.0f, 27.0f, 20.0f, 20.0f, 19.0f, 23.0f, 29.0f, 34.0f, 34.0f, 34.0f,
  46.0f, 46.0f, 46.0f, 35.0f, 25.0f, 25.0f, 25.0f, 19.0f, 19.0f, 24.0f, 29.0f, 29.0f, 29.0f,
  42.0f, 42.0f, 42.0f, 32.0f, 32.0f, 32.0f, 17.0f, 17.0f, 17.0f, 20.0f, 24.0f, 24.0f, 24.0f,
  29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f,
  29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f,
  29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f,
  29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f,
  29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 29.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f,
};
inline constexpr float k_headwear_turnDownU[143] = {
  0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, -3.0f, -10.0f, -10.0f, -10.0f, -10.0f, -10.0f, -10.0f,
  6.0f, 6.0f, 6.0f, 6.0f, 8.0f, 5.0f, 0.0f, -10.0f, -18.0f, -28.0f, -28.0f, -28.0f, -28.0f,
  4.0f, 4.0f, 4.0f, 9.0f, 13.0f, 13.0f, 6.0f, -4.0f, -17.0f, -30.0f, -44.0f, -44.0f, -44.0f,
  5.0f, 5.0f, 5.0f, 12.0f, 21.0f, 20.0f, 20.0f, 0.0f, -14.0f, -32.0f, -49.0f, -49.0f, -49.0f,
  7.0f, 7.0f, 7.0f, 16.0f, 23.0f, 23.0f, 23.0f, -16.0f, -16.0f, -35.0f, -52.0f, -52.0f, -52.0f,
  10.0f, 10.0f, 10.0f, 17.0f, 17.0f, 17.0f, -20.0f, -20.0f, -20.0f, -38.0f, -56.0f, -56.0f, -56.0f,
  16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, -41.0f, -41.0f, -41.0f, -41.0f, -41.0f, -41.0f,
  16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, -41.0f, -41.0f, -41.0f, -41.0f, -41.0f, -41.0f,
  16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, -41.0f, -41.0f, -41.0f, -41.0f, -41.0f, -41.0f,
  16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, -41.0f, -41.0f, -41.0f, -41.0f, -41.0f, -41.0f,
  16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, 16.0f, -41.0f, -41.0f, -41.0f, -41.0f, -41.0f, -41.0f,
};
inline constexpr float k_headwear_turnDownV[143] = {
  19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 14.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f, 9.0f,
  31.0f, 31.0f, 31.0f, 31.0f, 28.0f, 24.0f, 19.0f, 14.0f, 6.0f, -3.0f, -3.0f, -3.0f, -3.0f,
  32.0f, 32.0f, 32.0f, 32.0f, 31.0f, 30.0f, 26.0f, 18.0f, 7.0f, -5.0f, -18.0f, -18.0f, -18.0f,
  29.0f, 29.0f, 29.0f, 32.0f, 35.0f, 33.0f, 33.0f, 20.0f, 8.0f, -7.0f, -24.0f, -24.0f, -24.0f,
  25.0f, 25.0f, 25.0f, 30.0f, 33.0f, 33.0f, 33.0f, 6.0f, 6.0f, -11.0f, -30.0f, -30.0f, -30.0f,
  21.0f, 21.0f, 21.0f, 24.0f, 24.0f, 24.0f, 0.0f, 0.0f, 0.0f, -16.0f, -35.0f, -35.0f, -35.0f,
  19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, -23.0f, -23.0f, -23.0f, -23.0f, -23.0f, -23.0f,
  19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, -23.0f, -23.0f, -23.0f, -23.0f, -23.0f, -23.0f,
  19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, -23.0f, -23.0f, -23.0f, -23.0f, -23.0f, -23.0f,
  19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, -23.0f, -23.0f, -23.0f, -23.0f, -23.0f, -23.0f,
  19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, 19.0f, -23.0f, -23.0f, -23.0f, -23.0f, -23.0f, -23.0f,
};

inline const HairKeyformsData& GetHairKeyforms(HairKind kind) {
  static const HairKeyformsData kBangs = {
    k_bangs_turn, k_bangs_up, k_bangs_down, k_bangs_turnUpU, k_bangs_turnUpV, k_bangs_turnDownU, k_bangs_turnDownV,
    { true, 1.42f, -2.15f, -0.47f, -0.4f, 0.4f, 0.76f, k_bangs_domeProfile, 41 }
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

// Per-frame pre-blended 13x11 hair keyform grid (mathematically identical to HairKeyformOffset,
// computed ONCE per frame in ~1.5us so every hair vertex does 1 bilinear lookup instead of 4!).
struct BlendedHairGrid {
  float du[hair_detail::kNu * hair_detail::kNv]{};
  float dv[hair_detail::kNu * hair_detail::kNv]{};
  float sg = 1.0f;
  float domeScale = 0.0f;  // sg * t when dome is present, else 0
  bool hasDome = false;
};

inline void BuildBlendedHairGrid(HairKind kind, float yaw, float pitch, BlendedHairGrid& out) {
  const auto& k = hair_detail::GetHairKeyforms(kind);
  const float t = std::min(1.0f, std::fabs(yaw));
  const float sg = yaw < 0.0f ? -1.0f : 1.0f;
  const float p = std::min(1.0f, std::fabs(pitch));
  const bool up = pitch >= 0.0f;
  const float* upDown = up ? k.up : k.down;
  const float* turnUpDownU = up ? k.turnUpU : k.turnDownU;
  const float* turnUpDownV = up ? k.turnUpV : k.turnDownV;

  out.sg = sg;
  out.hasDome = k.dome.present;
  out.domeScale = k.dome.present ? (sg * t) : 0.0f;

  const float wTurnU = k.dome.present ? (-sg * t * p * 0.01f) : (sg * t * (1.0f - p) * 0.01f);
  const float wBothU = sg * t * p * 0.01f;
  const float wPitchV = (1.0f - t) * p * 0.01f;
  const float wBothV = t * p * 0.01f;

  constexpr int kCenterCol = hair_detail::kHalf - 1;  // col 6 => u = 0.0
  for (int row = 0; row < hair_detail::kNv; ++row) {
    const int rowBase = row * hair_detail::kNu;
    const int halfBase = row * hair_detail::kHalf;
    for (int col = 0; col < hair_detail::kNu; ++col) {
      const int idx = rowBase + col;
      const int absCol = col >= kCenterCol ? (col - kCenterCol) : (kCenterCol - col);
      out.du[idx] = wTurnU * k.turn[idx] + wBothU * turnUpDownU[idx];
      out.dv[idx] = wPitchV * upDown[halfBase + absCol] + wBothV * turnUpDownV[idx];
    }
  }
}

inline void SampleBlendedHairGrid(
    HairKind kind,
    const BlendedHairGrid& g,
    float u,
    float v,
    float& outDu,
    float& outDv,
    bool onLimb = false) {
  constexpr float kInvStep = 1.0f / hair_detail::kStep;
  const float x = (u * g.sg - hair_detail::kU0) * kInvStep;
  const float y = (v - hair_detail::kV0) * kInvStep;
  const float fx = std::clamp(x, 0.0f, static_cast<float>(hair_detail::kNu) - 1.0001f);
  const float fy = std::clamp(y, 0.0f, static_cast<float>(hair_detail::kNv) - 1.0001f);
  const int i = static_cast<int>(fx);  // fx >= 0 so truncation == floor
  const int j = static_cast<int>(fy);
  const float a = fx - static_cast<float>(i);
  const float b = fy - static_cast<float>(j);
  const float omA = 1.0f - a;
  const float omB = 1.0f - b;
  const float w00 = omA * omB;
  const float w10 = a * omB;
  const float w01 = omA * b;
  const float w11 = a * b;
  const int idx00 = j * hair_detail::kNu + i;
  const int idx01 = idx00 + hair_detail::kNu;

  float du = g.du[idx00] * w00 + g.du[idx00 + 1] * w10 + g.du[idx01] * w01 + g.du[idx01 + 1] * w11;
  const float dv = g.dv[idx00] * w00 + g.dv[idx00 + 1] * w10 + g.dv[idx01] * w01 + g.dv[idx01 + 1] * w11;

  if (g.hasDome) {
    float domeArgU = u * g.sg;
    if (onLimb) {
      domeArgU = domeArgU > 0.0f ? 1000.0f : (domeArgU < 0.0f ? -1000.0f : 0.0f);
    }
    const auto& k = hair_detail::GetHairKeyforms(kind);
    du += g.domeScale * hair_detail::DomeTurn(k.dome, domeArgU, v);
  }
  outDu = du;
  outDv = dv;
}

}  // namespace langrig

