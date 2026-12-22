#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "d3d11_texture_loader.hpp"
#include "langrig_graph.hpp"
#include "langrig_math.hpp"
#include "langrig_physics.hpp"
#include "langrig_postfx.hpp"
#include "langrig_skeleton.hpp"
#include "langrig_types.hpp"
#include "langrig_zip.hpp"
#include "../rhi/rhi_device.hpp"
#include "moc3_motion.hpp"
#include "moc3_native_parser.hpp"
#include "moc3_physics.hpp"

namespace langrig {

struct alignas(16) VSConstants {
  float canvasSize[2];
  float viewportSize[2];
  float pan[2];
  float offsetPx[2];
  float zoom;
  float _pad[3];
};

struct alignas(16) PSConstants {
  float opacity;
  float alphaCutoff;
  float ledGlow;
  float cheekBlush;
  float sparkleBoost;
  float useClip;
  int mode;
  int blendMode;
  float headAngles[2];
  float faceOrigin[2];
  float faceAxis[4];  // xyz = faceAxis, w = enableFaceTurnPlaneShade
  float nose[4];      // xyz = nose, w = enableNoseProfileShadow
  float noseAxis[4];  // xy = noseAxis
  float faceRows[4];  // xyz = faceRows
  float faceEdge[12][4];  // 24 float2 packed into 12 float4
  float mulColor[4];  // rgb = Cubism multiply tint, w = enable (>0.5)
  float scrColor[4];  // rgb = Cubism screen tint, w = unused
};

class LangRigEngine {
 public:
  LangRigEngine() = default;
  ~LangRigEngine();

  bool Initialize(
      ID3D11Device* device,
      ID3D11DeviceContext* context,
      const std::wstring& exeDir,
      uint32_t width,
      uint32_t height);
  bool InitializeWithRhi(
      rhi::IRhiDevice* rhiDevice,
      const std::wstring& exeDir,
      uint32_t width,
      uint32_t height) {
    if (!rhiDevice || rhiDevice->Backend() != rhi::BackendKind::D3D11) return false;
    return Initialize(
        static_cast<ID3D11Device*>(rhiDevice->NativeDevicePtr()),
        static_cast<ID3D11DeviceContext*>(rhiDevice->NativeContextPtr()),
        exeDir,
        width,
        height);
  }
  void Shutdown();
  void OnResize(uint32_t width, uint32_t height);

  bool AutoDiscoverAndLoadModel(const std::filesystem::path& explicitPath = {});
  bool LoadModelFromFile(const std::filesystem::path& l2rigPath, std::string* outError = nullptr);

  // Live file-watcher hot-reload (called automatically in UpdateAndRender, or manually via bridge)
  bool CheckHotReload();
  bool ReloadCurrentModel(std::string* outError = nullptr);
  bool RebuildPartsCache(std::string* outError = nullptr);

  // Agent-native JSON inspection & live patching
  nlohmann::json GetRigJson() const;
  bool PatchRigDotPath(
      const std::string& dotPath,
      const nlohmann::json& value,
      bool saveToDisk,
      std::string* outError = nullptr);
  bool SaveRigToDisk(std::string* outError = nullptr) const;

  // Real-time studio controls (backward-compatible with WebView2 React UI bridge)
  void SetParametersPatch(const std::unordered_map<std::string, float>& patch, bool isFullFrame);
  void SetParameterById(ParamId id, float value) {
    if (std::isfinite(value)) uiParams_[id] = value;
  }
  float GetUiParameter(ParamId id) const { return uiParams_[id]; }
  void SetVtsParameters(const std::unordered_map<std::string, float>& vtsParams, bool active);
  void SetVtsParametersFast(
      const ParamValues& vtsParams,
      const std::array<uint8_t, kParamCount>& mask,
      bool active);
  void SetExpression(const std::string& expressionId);
  void ToggleExpression(const std::string& expressionId);
  void SetActiveExpressions(const std::vector<std::string>& expressionIds);
  nlohmann::json GetMotionStatusJson() const;
  bool ControlMotionJson(const nlohmann::json& cmd, std::string* outError = nullptr);
  void TriggerEarTwitch(const std::string& side, float strength = 1.0f);
  void TriggerTailWag(float strength = 1.0f);
  void SetPartVisibilityPatch(const std::unordered_map<std::string, std::pair<bool, float>>& patch);
  void SetPartPatch(const std::unordered_map<std::string, PartPatch>& patch);
  void SetPhysicsConfig(const PhysicsConfig& cfg);
  void ResetPhysics();
  void SetViewConfig(const ViewConfig& viewCfg);
  ViewConfig ApplySmoothedCamera(const ViewConfig& base) const;
  void SnapSmoothedCamera();

  // Lightweight Post-Processing & Custom Hot-Reloadable HLSL Shader FX
  bool PatchPostFxJson(const nlohmann::json& patch, std::string* outError = nullptr);
  bool ReloadCustomShader(std::string* outError = nullptr);
  nlohmann::json GetPostFxStatusJson() const;

  // Spine-compatible Skeleton, IK, Slots, Skins & Clip Playback
  nlohmann::json GetSkeletonStatusJson() const;
  bool PatchSkeletonJson(const nlohmann::json& patch, std::string* outError = nullptr);
  bool ControlClipJson(const nlohmann::json& cmd, std::string* outError = nullptr);

  // Per-frame physics + D3D11 multi-pass render
  bool StepAndDeform(float dt);
  void RenderStage(
      const ViewConfig& stageView,
      ID3D11RenderTargetView* targetRtv,
      uint32_t width,
      uint32_t height);
  void UpdateAndRender(
      float dt,
      ID3D11RenderTargetView* targetRtv,
      uint32_t width,
      uint32_t height);

  // Single-Render Dual-Output Blit (Tier 3: reuse 4K OBS Clean-Feed for main Stage preview!)
  bool CanBlitObsToStage(
      const ViewConfig& obsView,
      uint32_t obsW,
      uint32_t obsH,
      const ViewConfig& stageView,
      uint32_t stageW,
      uint32_t stageH) const;
  void BlitResampledView(
      ID3D11ShaderResourceView* srcSrv,
      uint32_t srcW,
      uint32_t srcH,
      ID3D11RenderTargetView* dstRtv,
      uint32_t dstW,
      uint32_t dstH,
      const ViewConfig& srcView,
      const ViewConfig& dstView);

  // Zero-redeformation clean-feed pass for OBS Spout2 / OBS Output Window (reuses already-deformed meshes!)
  void RenderCleanFeed(
      const ViewConfig& viewOverride,
      ID3D11RenderTargetView* targetRtv,
      uint32_t width,
      uint32_t height);

  // Fast in-memory PNG snapshot of the current deformed pose (for OBS Browser Source / live preview)
  bool CaptureCurrentFramePng(
      const ViewConfig& viewOverride,
      uint32_t width,
      uint32_t height,
      std::vector<uint8_t>& outPng);

  // Headless D3D11 offscreen snapshot & contact sheet CLI
  bool RenderPoseToRgba(
      const nlohmann::json& paramsPatchJson,
      uint32_t width,
      uint32_t height,
      std::vector<uint8_t>& outRgba,
      const ViewConfig* viewOverride = nullptr);
  bool RenderPoseToPng(
      const nlohmann::json& paramsPatchJson,
      uint32_t width,
      uint32_t height,
      const std::filesystem::path& outPngPath,
      const ViewConfig* viewOverride = nullptr);
  bool RenderSheetToPng(
      const std::filesystem::path& specJsonPath,
      const std::filesystem::path& outPngPath,
      std::string* outError = nullptr);

  bool IsModelLoaded() const { return modelLoaded_; }
  bool LastFrameVisualChanged() const { return lastFrameVisualChanged_; }
  void MarkVisualDirty() { lastRenderHadDirtyView_ = true; }
  void DrawCheckerboardBackdrop(
      ID3D11RenderTargetView* targetRtv,
      uint32_t width,
      uint32_t height,
      bool darkTheme);
  nlohmann::json GetStatusJson(float currentFps) const;
  nlohmann::json GetVramBreakdownJson() const;
  void PatchLivePerfIntoJson(nlohmann::json& j) const;
  void ReleaseUnusedAuxTargets(uint32_t keepW1, uint32_t keepH1, uint32_t keepW2, uint32_t keepH2);
  void TrimDxgiDevice();

 private:
  friend struct RigExporterFriend;
  enum class BustMode : uint8_t { NONE = 0, SOFT = 1, RIGID = 2 };

  struct TailSpineMetrics {
    float rootX = 0.0f;
    float rootY = 0.0f;
    float centerX = 0.0f;
    float dirX = 0.0f;
    float dirY = 1.0f;
    float perpX = 1.0f;
    float perpY = 0.0f;
    float maxProj = 1.0f;
  };

  struct UnifiedRigAnchors {
    float headBase0X = 0.0f;
    float headBase0Y = 0.0f;
    float neckBase0X = 0.0f;
    float neckBase0Y = 0.0f;
    TailSpineMetrics tailSpine;
    bool hasSkirtBounds = false;
    float skirtX = 0.0f, skirtY = 0.0f, skirtW = 1.0f, skirtH = 1.0f;
    HairRootBand hairRoots;
    bool hasBackHairBounds = false;
    float backHairTopY = 0.0f, backHairH = 1.0f;
    bool hasBangsBounds = false;
    float bangsTopY = 0.0f, bangsH = 1.0f;
    bool hasSideHairL = false;
    float sideHairLRootX = 0.0f, sideHairLRootY = 0.0f, sideHairLTopY = 0.0f, sideHairLH = 1.0f;
    bool hasSideHairR = false;
    float sideHairRRootX = 0.0f, sideHairRRootY = 0.0f, sideHairRTopY = 0.0f, sideHairRH = 1.0f;
    bool hasMultiTwintailL = false;
    float twintailLRootX = 0.0f, twintailLRootY = 0.0f, twintailLBottomY = 0.0f;
    bool hasMultiTwintailR = false;
    float twintailRRootX = 0.0f, twintailRRootY = 0.0f, twintailRBottomY = 0.0f;
    bool hasArmL = false;
    float armLRootX = 0.0f, armLRootY = 0.0f, armLTopY = 0.0f, armLH = 1.0f;
    bool hasArmR = false;
    float armRRootX = 0.0f, armRRootY = 0.0f, armRTopY = 0.0f, armRH = 1.0f;
    bool hasHeadFinL = false;
    float headFinLRootX = 0.0f, headFinLRootY = 0.0f;
    bool hasHeadFinR = false;
    float headFinRRootX = 0.0f, headFinRRootY = 0.0f;
    bool hasHeaddressBase = false;
    float headdressRootX = 0.0f, headdressRootY = 0.0f;
    float eyeGazeScaleX = 1.0f;
    float eyeGazeScaleY = 1.0f;
    float eyeBlinkScale = 1.0f;
  };

  struct LoadedHead9AxisGroup {
    std::string group;
    PartRect bounds;
    float invW = 1.0f;
    float invH = 1.0f;
    Head9AxisGridSet gridSet;
    std::array<float, 16> liveDx{};
    std::array<float, 16> liveDy{};
    bool active = false;
  };

  struct LoadedPart {
    PartMeta meta;
    size_t baseOrderIndex = 0;
    const Head9AxisGridSet* head9AxisPartGrid = nullptr;
    int head9AxisGroupIndex = -1;
    PartRole role = PartRole::FALLBACK_BODY;
    BustMode bustMode = BustMode::NONE;
    float bustAnchorX = 0.0f;
    float bustAnchorY = 0.0f;
    float sideSign = 0.0f;
    bool isExactId = false;
    bool isBowHead = false;
    bool isNeckSubPart = false;
    bool isChestDarkHair = false;
    bool isIrisGlow = false;
    bool isTailGlow = false;
    bool isGlowOverlay = false;
    float glowPhase = 0.0f;
    bool isSkirtPanel = false;
    bool isSkirtRibbon = false;
    bool isBackLayer = false;
    float hashPhase = 0.0f;
    float rootX = 0.0f;
    float rootY = 0.0f;

    qitide::LoadedTextureD3D11 texture;
    std::filesystem::path texPath;
    PartRect texRect;
    uint32_t maxTexEdge = 0;
    bool needAlpha = false;
    int bakedStackIndex = -1;
    uint32_t motionDomainMask = 0xFFu;
    bool hasValidDeform = false;
    std::array<float, 10> prevSampleVerts{};  // 5 sample points (TL,TR,BL,BR,Center) for O(1) motion check
    float frameDispPx = 999.0f;
    bool prevFrameVisible = false;
    float prevFrameOpacity = -1.0f;
    LayerBlendMode prevFrameBlendMode = LayerBlendMode::Normal;
    float prevFrameLedGlow = -1.0f;
    float prevFrameCheekBlush = -1.0f;
    float prevFrameSparkleBoost = -1.0f;
    bool attrsChangedThisFrame = true;
    UINT baseVertexLocation = 0;
    UINT startIndexLocation = 0;
    UINT startWireIndexLocation = 0;
    UINT indexCount = 0;
    UINT wireIndexCount = 0;
    int clipByIndex = -1;
    int gripTargetIndex = -1;
    bool hasPairedGlowOverlay = false;

    std::vector<float> basePositions;
    std::vector<float> deformedPositions;
    std::vector<float> uvs;     // Logical [0..1] parametric coords over meta.bounds (for DeformPart)
    std::vector<float> texUvs;  // Actual [0..1] texture UV coords over cropped PNG textureRect
    // Contiguous 8-padded SoA geometry arrays for zero-tail AVX2/SSE2 batch deformation
    size_t vertCount = 0;
    std::vector<float> baseX;
    std::vector<float> baseY;
    std::vector<float> uvU;
    std::vector<float> uvV;
    std::vector<float> preHairRootW;
    std::vector<float> preW1;
    std::vector<float> preW2;
    std::vector<float> preStrandW;
    // Spine-compatible Skeletal Attachment & 4-Bone SoA Linear Blend Skinning (AVX2 aligned)
    bool isCustomMesh = false;
    bool hasLbsSkinning = false;
    bool skinHybrid = true;
    int rigidBoneIndex = -1;
    std::vector<uint16_t> skinBoneIdx0, skinBoneIdx1, skinBoneIdx2, skinBoneIdx3;
    std::vector<float> skinLocalX0, skinLocalY0, skinWeight0;
    std::vector<float> skinLocalX1, skinLocalY1, skinWeight1;
    std::vector<float> skinLocalX2, skinLocalY2, skinWeight2;
    std::vector<float> skinLocalX3, skinLocalY3, skinWeight3;
    // Separable column/row cubic Bernstein basis tables for O(cols+rows) warp evaluation
    std::vector<float> colBu0;
    std::vector<float> colBu1;
    std::vector<float> colBu2;
    std::vector<float> colBu3;
    std::vector<float> rowBv4;  // (rows+1) * 4 floats
    std::vector<float> h9GrpColBu0;
    std::vector<float> h9GrpColBu1;
    std::vector<float> h9GrpColBu2;
    std::vector<float> h9GrpColBu3;
    std::vector<float> h9GrpRowBv4;  // (rows+1) * 4 floats
    // Sparse non-zero neck-join vertices (avoids testing ~3,300 vertices per frame)
    std::vector<uint32_t> neckJoinIndices;
    std::vector<float> neckJoinWeights;
    size_t neckPrefixVerts = 0;  // contiguous rows with by0 < fNeckCollarY_ for BODY_INNER / BODY_GENERIC
    struct PrecompVert {
      float w1 = 0.0f;         // Role-specific static weight 1 (sin/pow/bezier/chestBell/chinLock)
      float w2 = 0.0f;         // Role-specific static weight 2 (tip pow/ear tipT/dropCurve)
      float hairRootW = 0.0f;  // Precomputed ComputeHairRootWeight(anchors_.hairRoots, by0, gv)
      float neckJoinW = 0.0f;  // Precomputed smoothstep weight for neckJoin (0 when outside radius)
      float extra = 0.0f;      // Tail: s (0..1) / Lashes: smile bezier curve
      float extra2 = 0.0f;     // Tail: sin(s*pi*1.75)
      float extra3 = 0.0f;     // Tail: cos(s*pi*1.75)
    };
    std::vector<PrecompVert> precompVerts;
    bool isReferencedByOther = false;
    int cols = 1;
    int rows = 1;
    std::vector<float> uBreaks;
    std::vector<float> vBreaks;

    AlphaMap alpha;
    std::vector<float> lineDist;

    float liveOpacity = 1.0f;
    float liveLedGlow = 0.0f;
    float liveCheekBlush = 0.0f;
    float liveSparkleBoost = 0.0f;
  };

  struct SharedMeshVertex {
    float x;
    float y;
    float u;
    float v;
  };

  struct LidEdges {
    bool valid = false;
    size_t partIdx = 0;
    std::vector<float> top;
    std::vector<float> bot;
    int i0 = 0;
    int i1 = 0;
  };

  struct JawCache {
    bool valid = false;
    size_t partIdx = 0;
    std::vector<float> ys;
  };

  struct CoMovingBakedStack {
    size_t basePartIndex = 0;
    std::vector<size_t> memberIndices;
    uint32_t texW = 0;
    uint32_t texH = 0;
    PartRect bakeRect;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> bakedTex;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> bakedRtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> bakedSrv;
    bool dirty = true;
    bool active = false;
    bool hasVisibleMember = false;
    bool keepMemberTextures = false;
    uint64_t evictedMemberVramBytes = 0;
  };

  struct StaticBandCache {
    size_t orderStart = 0;
    size_t orderEnd = 0;
    std::vector<size_t> partIndices;
    std::vector<float> snapVerts;  // 10 floats per part (5 sample vertices)
    std::vector<float> snapAttrs;  // 6 floats per part (vis, op, bm, glow, blush, sparkle)
    float snapFaceAx = 0.0f;
    float snapFaceAy = 0.0f;
    bool snapOpaqueBg = false;
    float snapBgR = 0.0f, snapBgG = 0.0f, snapBgB = 0.0f;
    bool snapFxActive = false;
    float snapZoom = 0.0f, snapPanX = 0.0f, snapPanY = 0.0f;
    bool snap9Axis = false;

    uint32_t cropX = 0, cropY = 0, cropW = 0, cropH = 0;
    uint32_t texW = 0, texH = 0;
    DXGI_FORMAT texFormat = DXGI_FORMAT_UNKNOWN;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    bool valid = false;
    uint32_t stableFrames = 0;
    uint32_t unusedFrames = 0;
    uint32_t cooldownFrames = 0;  // Anti-thrash rebuild cooldown so blinking/breathing never spikes GPU
    uint32_t effectiveDraws = 0;
    size_t candidateStart = 0;
    size_t candidateEnd = 0;

    void ReleaseGpu() {
      srv.Reset();
      rtv.Reset();
      tex.Reset();
      texW = texH = 0;
      cropX = cropY = cropW = cropH = 0;
      valid = false;
      stableFrames = 0;
      unusedFrames = 0;
      cooldownFrames = 0;
      effectiveDraws = 0;
    }
  };

  struct AuxRenderTargets {
    uint32_t w = 0;
    uint32_t h = 0;
    // Lazy depth-stencil texture (allocated ONLY when bangs/overBangs/non-skull stencil pass runs)
    Microsoft::WRL::ComPtr<ID3D11Texture2D> dsvTex;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> dsv;
    // Lazy R8_UNORM clip mask texture (4x smaller than RGBA8; allocated ONLY when DrawClipMask runs)
    Microsoft::WRL::ComPtr<ID3D11Texture2D> clipTex;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> clipRtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> clipSrv;
    // Lazy backdrop snapshot texture allocated ONLY when a part uses a non-normal PS blend mode
    uint32_t backdropW = 0;
    uint32_t backdropH = 0;
    DXGI_FORMAT backdropFormat = DXGI_FORMAT_UNKNOWN;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> backdropTex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> backdropSrv;
    // Tier 2B: Up to 2 tight-cropped quasi-static contiguous band caches (Back/Full + Front)
    std::array<StaticBandCache, 2> staticBands{};
  };

  bool LoadModelInternal(
      const std::filesystem::path& l2rigPath,
      bool forceRebuildCache,
      std::string* outError);
  bool InitD3DResources();
  bool CreateAuxRenderTargets(uint32_t width, uint32_t height, AuxRenderTargets& outSlot);
  bool EnsureAuxDsv(AuxRenderTargets& slot);
  bool EnsureAuxClip(AuxRenderTargets& slot);
  bool EnsureRenderTargets(uint32_t width, uint32_t height);
  void InvalidateAllStaticBands(bool releaseGpu = false);
  bool EnsureStaticBandTexture(
      StaticBandCache& band,
      uint32_t cropW,
      uint32_t cropH,
      uint32_t maxW,
      uint32_t maxH,
      bool matchFullViewport,
      DXGI_FORMAT fmt);
  void BlitStaticBandToTarget(
      const StaticBandCache& band,
      ID3D11RenderTargetView* targetRtv,
      ID3D11DepthStencilView* targetDsv,
      uint32_t targetW,
      uint32_t targetH);
  void FlushAndSyncGpu(bool waitEvent);
  void ReleaseParts();
  bool ParseRigJsonIntoManifest(
      const nlohmann::json& j,
      const std::filesystem::path& baseDir,
      RigManifest& outManifest,
      std::string* outError);
  void ApplyHotReloadableFields(const RigManifest& next);
  void BuildDerivedCaches();
  void ReleaseBakedStacks(bool reloadEvictedTextures);
  bool EnsurePartTextureLoaded(LoadedPart& part);
  void BuildCoMovingBakedStacks();
  bool BakeCoMovingStack(CoMovingBakedStack& stack, bool evictMemberTextures);
  void EnsureBakedStacksUpToDate();
  void MarkPartBakedStackDirty(size_t partIdx);
  void ComputeUnifiedAnchors();
  void MeasureMouthLines();
  void BuildJawCache();
  void BuildLidCaches();
  void BuildMouthEdgeCache();
  void BuildFaceProfileCache();

  // Frame deformation helpers
  void RebuildPartPrecompCache();
  void Rotate2D(float x, float y, float px, float py, float rad, float& outX, float& outY) const;
  void ApplyBustField(float x, float y, float& outX, float& outY) const;
  void EvalBodyPoint(float xIn, float yIn, float depthParallax, bool applyBreathLift, float& outX, float& outY) const;
  void ApplyHeadTransformSkull(
      SkullSurface& sk, PartRole sRole,
      float x, float y, float depthParallaxX, float depthParallaxY, float perspScale,
      bool facialFeature, float& outX, float& outY) const;
  void ApplyHeadTransform(
      float x, float y, float depthParallaxX, float depthParallaxY, float perspScale,
      bool facialFeature, float& outX, float& outY);
  void ApplyHairTransformSkull(
      SkullSurface& sk, PartRole sRole,
      float x, float y, float rootWeight, float depthX, float depthY, float perspective,
      float& outX, float& outY) const;
  void ApplyHairTransform(
      float x, float y, float rootWeight, float depthX, float depthY, float perspective,
      float& outX, float& outY);
  void RelaxHair(float restY, float relaxFactor, bool isBackHair, float& ioX, float& ioY) const;
  void ApplyNeckDeform(float xIn, float yIn, float& outX, float& outY) const;
  float JawYAt(float x) const;
  float LidYAt(bool left, float x, bool bottom = false) const;
  float LidOutside(bool left, float x) const;
  void FaceRestToLive(float x, float y, float& outX, float& outY);
  void MouthShape(PartRole role, const PartRect& b, float px, float py, float u, float v, float& outX, float& outY) const;
  void KeepMouthLine(const LoadedPart& part, size_t vertIdx, PartRole role, const PartRect& b, float px, float py, float& ioX, float& ioY) const;

  void EnsureDeformWorkers();
  void StopDeformWorkers();
  void PrepareFrameKinematics(
      const ParamValues& p, float timeSec, bool active9Axis,
      float shoulderAngleYDeg, float shoulderAngleZDeg);
  void DeformPart(LoadedPart& part, const ParamValues& p, bool neckOnly = false);
  void ApplyGripBindings();

  // D3D11 Draw helpers
  void UpdateFrameDeformation(
      const ParamValues& params, float timeSec, bool active9Axis, bool forceExact = false);
  void RenderDeformed(
      const ViewConfig& view,
      ID3D11RenderTargetView* targetRtv,
      uint32_t width,
      uint32_t height,
      bool cacheAuxTargets = true,
      bool isObsPass = false);
  void RenderInternal(
      const ParamValues& params,
      const ViewConfig& view,
      ID3D11RenderTargetView* targetRtv,
      uint32_t width,
      uint32_t height,
      float timeSec,
      bool cacheAuxTargets = true);
  void DrawClipMask(
      LoadedPart& maskPart,
      AuxRenderTargets& activeAux,
      ID3D11RenderTargetView* mainRtv,
      ID3D11DepthStencilView* mainDsv,
      uint32_t width,
      uint32_t height);
  bool EnsureBackdropTarget(AuxRenderTargets& aux, uint32_t width, uint32_t height, DXGI_FORMAT fmt);
  void DrawPartWithBlend(
      LoadedPart& part,
      ID3D11Texture2D* sceneTex,
      const D3D11_TEXTURE2D_DESC& sceneDesc,
      AuxRenderTargets& activeAux,
      bool sceneIsTransparent,
      bool& ioUsingBlendPs,
      ID3D11BlendState*& ioCurBlend,
      float opacity,
      float ledGlow,
      float cheekBlush,
      float sparkleBoost,
      float offsetX,
      float offsetY,
      bool useClip);
  void DrawPartMesh(
      LoadedPart& part,
      float opacity,
      float ledGlow,
      float cheekBlush,
      float sparkleBoost,
      int mode,
      float offsetX = 0.0f,
      float offsetY = 0.0f,
      bool useClip = false,
      int blendMode = 0,
      ID3D11ShaderResourceView* srvOverride = nullptr);

  ID3D11Device* device_ = nullptr;
  ID3D11DeviceContext* context_ = nullptr;
  std::filesystem::path exeDir_;
  std::filesystem::path currentModelPath_;
  std::filesystem::path currentHead9AxisPath_;
  std::filesystem::path currentSourcePsdPath_;
  std::filesystem::path currentPartsCacheDir_;
  std::filesystem::file_time_type lastRigWriteTime_{};
  std::filesystem::file_time_type lastH9WriteTime_{};
  std::filesystem::file_time_type lastPsdWriteTime_{};
  bool lastLoadWasCacheHit_ = false;
  std::chrono::steady_clock::time_point lastHotReloadPoll_{};
  uint32_t hotReloadCount_ = 0;
  uint64_t vramEstimateBytes_ = 0;
  uint32_t croppedPartCount_ = 0;
  uint64_t savedVramCropBytes_ = 0;
  uint32_t bakedStackCount_ = 0;
  uint32_t bakedPartCount_ = 0;
  uint64_t savedVramBakeBytes_ = 0;
  bool anyBakedStackDirty_ = false;
  bool lastFrameSharedDualOutput_ = false;
  uint32_t lastFrameStaticCacheHitBands_ = 0;
  uint32_t lastFrameStaticCacheSkippedDraws_ = 0;
  uint32_t lastFrameSkippedDeforms_ = 0;
  uint64_t staticCacheVramBytes_ = 0;
  bool forceFullDeform_ = true;
  bool forceDeformZeroOpacity_ = false;
  bool hasLastDeformDomains_ = false;
  bool allPartsMarkedZeroDisp_ = false;
  ParamValues lastDeformDomainParams_{};
  float lastShoulderAngleY_ = 0.0f;
  float lastShoulderAngleZ_ = 0.0f;
  float lastEarSmileL_ = 0.0f;
  float lastEarSmileR_ = 0.0f;
  bool lastDeformActive9Axis_ = false;
  float lastDeformTimeSec_ = -1.0f;
  float lastAmbientSyncSec_ = -1.0f;
  float lastFastPhysicsSec_ = -1.0f;
  uint32_t lastFrameDirtyDomains_ = 0;
  uint64_t totalStepFrames_ = 0;
  uint64_t zeroSubmitSkipFrames_ = 0;
  float curViewportOffsetX_ = 0.0f;
  float curViewportOffsetY_ = 0.0f;

  nlohmann::json rawRigJson_;
  RigManifest manifest_;
  bool modelLoaded_ = false;
  uint32_t viewportW_ = 1280;
  uint32_t viewportH_ = 720;

  // D3D11 pipeline objects
  Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> psBlend_;
  Microsoft::WRL::ComPtr<ID3D11VertexShader> blitVs_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> blitPs_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> blitCb_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> bakeQuadVb_;
  Microsoft::WRL::ComPtr<ID3D11InputLayout> inputLayout_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> vsCb_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> psCb_;
  Microsoft::WRL::ComPtr<ID3D11RasterizerState> rastState_;
  Microsoft::WRL::ComPtr<ID3D11SamplerState> samplerLinear_;
  Microsoft::WRL::ComPtr<ID3D11BlendState> blendPremul_;
  Microsoft::WRL::ComPtr<ID3D11BlendState> blendAdditive_;
  Microsoft::WRL::ComPtr<ID3D11BlendState> blendMultiply_;
  Microsoft::WRL::ComPtr<ID3D11BlendState> blendScreen_;
  Microsoft::WRL::ComPtr<ID3D11BlendState> blendReplace_;
  Microsoft::WRL::ComPtr<ID3D11BlendState> blendWire_;
  Microsoft::WRL::ComPtr<ID3D11BlendState> blendNoColor_;
  Microsoft::WRL::ComPtr<ID3D11DepthStencilState> dsDisabled_;
  Microsoft::WRL::ComPtr<ID3D11DepthStencilState> dsStencilWrite_;
  Microsoft::WRL::ComPtr<ID3D11DepthStencilState> dsStencilTestEq_;
  Microsoft::WRL::ComPtr<ID3D11Query> gpuSyncQuery_;

  // Dynamic resolution-dependent targets (2-slot cache so Stage + OBS Clean Feed never reallocate!)
  std::array<AuxRenderTargets, 2> auxTargets_{};
  size_t activeAuxSlot_ = 0;
  size_t nextAuxEvictSlot_ = 0;
  ID3D11DepthStencilView* dsv_ = nullptr;
  ID3D11RenderTargetView* clipRtv_ = nullptr;
  ID3D11ShaderResourceView* clipSrv_ = nullptr;

  // Cached offscreen capture targets for fast in-memory OBS Browser Source PNG frames
  uint32_t obsCapW_ = 0;
  uint32_t obsCapH_ = 0;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> obsCapRtTex_;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> obsCapRtv_;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> obsCapStagingTex_;

  // Dual-stream unified per-model vertex buffers (Stream 0: DYNAMIC float2 pos 109KB; Stream 1: IMMUTABLE float2 uv 109KB)
  Microsoft::WRL::ComPtr<ID3D11Buffer> sharedPosBuffer_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> sharedUvBuffer_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> sharedIndexBuffer_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> sharedWireIndexBuffer_;
  std::vector<float> sharedStagingPos_;
  size_t totalVertices_ = 0;
  bool sharedVbDirty_ = true;

  // Per-frame reusable buffers, VSConstants & PSConstants caches (eliminates redundant Map/Unmap stalls)
  std::vector<size_t> drawOrder_;
  std::vector<size_t> activeBangs_;
  std::vector<uint8_t> deformRunMask_;
  bool hasDeformedFrame_ = false;
  bool lastFrameVisualChanged_ = true;
  bool lastRenderHadDirtyView_ = true;
  bool hasSortedDrawOrder_ = false;
  float lastSortedAngleX_ = 9999.0f;
  uint32_t lastFrameDeformedParts_ = 0;
  size_t lastFrameDeformedVerts_ = 0;
  float lastPhysMs_ = 0.0f;
  float lastPrepKinMs_ = 0.0f;
  float lastDeformLoopMs_ = 0.0f;
  float lastPostDeformMs_ = 0.0f;
  ParamValues lastDeformedParams_;
  bool vsCbValid_ = false;
  float lastVsCanvasW_ = 0.0f;
  float lastVsCanvasH_ = 0.0f;
  float lastVsViewportW_ = 0.0f;
  float lastVsViewportH_ = 0.0f;
  float lastVsPanX_ = 0.0f;
  float lastVsPanY_ = 0.0f;
  float lastVsOffsetX_ = 0.0f;
  float lastVsOffsetY_ = 0.0f;
  float lastVsZoom_ = 0.0f;
  bool psCbValid_ = false;
  float lastPsOpacity_ = -1.0f;
  float lastPsLedGlow_ = -1.0f;
  float lastPsCheekBlush_ = -1.0f;
  float lastPsSparkleBoost_ = -1.0f;
  bool lastPsUseClip_ = false;
  int lastPsMode_ = -1;
  int lastPsBlendMode_ = -1;
  bool lastPsIsFace_ = false;
  ID3D11ShaderResourceView* lastBoundSrv0_ = nullptr;

  // Persistent worker pool for high-vertex-count parallel CPU deformation (>= 10k verts)
  std::vector<std::thread> deformWorkers_;
  std::mutex deformMu_;
  std::condition_variable deformCv_;
  bool deformStop_ = false;
  uint64_t deformJobGen_ = 0;
  const ParamValues* deformJobParams_ = nullptr;
  std::atomic<size_t> deformNextPart_{0};
  std::atomic<size_t> deformRemainingWorkers_{0};

  // Pre-resolved fast part indices (zero per-frame hash/string lookups)
  int faceBaseIndex_ = -1;
  int eyeLScleraIndex_ = -1;
  int eyeRScleraIndex_ = -1;
  bool hasDedicatedBlush_ = false;
  bool hasEarRole_ = false;

  // Loaded parts & indices
  std::vector<LoadedPart> parts_;
  std::vector<CoMovingBakedStack> bakedStacks_;
  std::unordered_map<std::string, size_t> partIndexById_;
  std::vector<size_t> allBangsIndices_;
  int exactBangsIndex_ = -1;
  std::vector<size_t> lashThroughIndices_;
  std::vector<size_t> browIndices_;
  std::vector<size_t> mouthCavityIndices_;
  std::vector<size_t> mouthTongueIndices_;
  std::vector<size_t> mouthTongueOutIndices_;
  std::vector<LoadedHead9AxisGroup> head9AxisGroups_;
  bool hasBoundHead9AxisGrids_ = false;
  bool hasDynamicZShift_ = false;
  bool hasIndependentPupilsL_ = false;
  bool hasIndependentPupilsR_ = false;

  UnifiedRigAnchors anchors_;
  ExpressionFrame expressionFrame_;
  FaceProfile faceProfile_;
  JawCache jawCache_;
  LidEdges lidEdgesL_;
  LidEdges lidEdgesR_;
  MouthBendEdges mouthEdges_;
  bool hasNoseRest_ = false;
  float noseRestX_ = 0.0f;
  float noseRestY_ = 0.0f;

  // Physics & live studio parameters
  PhysicsEngine physics_;
  PhysicsConfig physicsCfg_;
  ViewConfig viewCfg_;
  PostFxPipeline postFx_;
  ParamValues uiParams_;
  ParamValues vtsParams_;
  std::array<uint8_t, kParamCount> vtsMask_{};
  bool vtsUseFastMask_ = false;
  bool vtsActive_ = false;
  std::unordered_map<std::string, float> vtsRawMap_;
  std::string activeExpression_ = "default";
  double elapsedSec_ = 0.0;

  // Per-frame cached kinematics
  SkullSurface skull_;
  SkullFrameCache skullFrameCache_;
  PartRole skullRole_ = PartRole::FACE_BASE;
  Body6DofFrame body6Dof_;
  float poseSpan_ = 0.0f;
  float fHairSpan_ = 66.0f;
  float shoulderLift_ = 0.0f;
  float shoulderSlope_ = 0.0f;
  bool fHead9AxisActive_ = false;
  float fHead9AxisParallaxScale_ = 1.0f;
  float fAx_ = 0.0f, fAy_ = 0.0f, fAzRad_ = 0.0f;
  float fBx_ = 0.0f, fBy_ = 0.0f, fBzRad_ = 0.0f;
  float fBreath_ = 0.5f;
  float fBodyPivotX_ = 0.0f, fBodyPivotY_ = 0.0f;
  float fNeckBase0X_ = 0.0f, fNeckBase0Y_ = 0.0f;
  float fNeckCollarY_ = 0.0f, fNeckSpan_ = 24.0f;
  float fHeadBase0X_ = 0.0f, fHeadBase0Y_ = 0.0f;
  float fUpperSpan_ = 1.0f;
  float fInvUpperSpan_ = 1.0f;
  float fInvChestSpan_ = 0.0f;
  float fBodyLiftCoeff_ = 0.0f;
  float fBodyShoulderXCoeff_ = 0.0f;
  float fBodyRollCoeff_ = 0.0f;
  float fBodyShrinkX_ = 0.0f;
  bool fFaceWarpActive_ = false;
  float fLiveNeckBaseX_ = 0.0f, fLiveNeckBaseY_ = 0.0f;
  float fLiveBodyRollAtNeck_ = 0.0f;
  float fNeckUpright_ = 0.0f;
  float fNeckPitchY_ = 0.0f;
  float fNeckRoll_ = 0.0f;
  float fNeckFollowX_ = 0.0f;
  bool fCollarPinned_ = false;
  float fChestTopY_ = 0.0f;
  float fLiveHeadPivotX_ = 0.0f, fLiveHeadPivotY_ = 0.0f;
  float fTotalHeadRoll_ = 0.0f;
  float lastHeadPivotX_ = 0.0f, lastHeadPivotY_ = 0.0f;
  float lastHeadRoll_ = 0.0f;
  bool hasLastHeadPivot_ = false;
  bool lastFrameBody6DofActive_ = false;
  float fCosHeadRoll_ = 1.0f, fSinHeadRoll_ = 0.0f;
  float fOpenL_ = 1.0f, fOpenR_ = 1.0f;
  float fSmileL_ = 0.0f, fSmileR_ = 0.0f;
  float fEyeGazeLX_ = 0.0f, fEyeGazeLY_ = 0.0f;
  float fEyeGazeRX_ = 0.0f, fEyeGazeRY_ = 0.0f;
  float fStarry_ = 0.0f;
  float fMouthOpen_ = 0.0f, fMouthForm_ = 0.25f, fMouthFunnel_ = 0.0f, fMouthPucker_ = 0.0f, fMouthX_ = 0.0f;
  float fMouthTongueOut_ = 0.0f;
  bool fHasVisibleDedicatedTongueOut_ = false;
  bool fHasDrawnMouthCavity_ = false;
  float fMouthPress_ = 0.0f, fMouthShrug_ = 0.0f, fMouthUpperUp_ = 0.0f, fMouthLowerDown_ = 0.0f;
  float fNoseSneer_ = 0.0f, fCheekPuff_ = 0.0f;
  float fClosedFactorL_ = 0.0f, fClosedFactorR_ = 0.0f;
  float fSmileClosedL_ = 0.0f, fSmileClosedR_ = 0.0f;
  bool fLashBend_ = true;
  bool fMouthLine_ = false;
  bool fMouthBend_ = true;
  MouthBendKinematics fMouthBendKin_;
  float fPoutBlend_ = 0.0f;
  float fOpenAlpha_ = 0.0f;
  float fClosedMouthAlpha_ = 1.0f;
  float fMouthScaleX_ = 1.0f;
  float fMouthScaleY_ = 1.0f;
  float fMouthShiftX_ = 0.0f;
  bool fTailTravelActive_ = false;
  float fTimeSec_ = 0.0f;
  bool fBustActive_ = false;
  float fBustDX_ = 0.0f, fBustDY_ = 0.0f, fBustSquash_ = 0.0f;
  float fBustLX_ = 0.0f, fBustLY_ = 0.0f, fBustRX_ = 0.0f, fBustRY_ = 0.0f;
  float fBustInvRx_ = 1.0f, fBustInvRy_ = 1.0f, fBustRx_ = 1.0f, fBustRy_ = 1.0f;
  float fBustBoxMinX_ = 0.0f, fBustBoxMaxX_ = 0.0f, fBustBoxMinY_ = 0.0f, fBustBoxMaxY_ = 0.0f;

  std::array<float, 16> faceWarpDx_{};
  std::array<float, 16> faceWarpDy_{};
  std::array<float, 16> backHairWarpDx_{};
  std::array<float, 16> backHairWarpDy_{};
  std::array<float, 16> skirtWarpDx_{};
  std::array<float, 16> skirtWarpDy_{};

  // Spine-compatible Skeleton Runtime + Debug Overlay Buffers
  SkeletonRuntime skeleton_;
  // LangRig v2 Package (.l2rig ZIP or isomorphic directory) + Pure Data-Driven Graph Runtime
  PackageFs pkgFs_;
  RigGraphRuntime v2Graph_;
  bool v2PackageActive_ = false;
  bool v2PureDataDriven_ = false;
  float v2LastDt_ = 0.0f;
  std::vector<V2EvaluatedPartState> v2PartStates_;
  void UpdatePureV2GraphDeformation(const ParamValues& params, float dt, bool runPhysics);
  uint64_t lastSkeletonPoseVersion_ = 0;
  bool skeletonChangedThisFrame_ = false;
  Microsoft::WRL::ComPtr<ID3D11Buffer> skeletonOverlayPosVb_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> skeletonOverlayUvVb_;
  UINT skeletonOverlayVertexCap_ = 0;
  std::vector<SkeletonOverlaySegment> skeletonOverlaySegs_;
  void DrawSkeletonOverlay();
  void BindSkeletonToParts();

  // Embedded Zero-DLL Native .moc3 Runtime (100% fidelity Cubism v1..v6 + .physics3.json)
  struct Moc3DrawableBinding {
    int drawableIndex = 0;
    int textureIndex = 0;
    uint8_t constantFlags = 0;
    int extendedBlendMode = -1;
    UINT baseVertex = 0;
    UINT startIndex = 0;
    UINT indexCount = 0;
    uint32_t vertexCount = 0;
    std::vector<int> maskIndices;
  };

  struct Moc3PoseGroupItem {
    int partIdx = -1;
    std::vector<int> linkPartIndices;
  };

  bool moc3Active_ = false;
  std::unique_ptr<moc3_native::NativeMoc3Model> moc3Model_;
  Moc3PhysicsSolver moc3Physics_;
  Moc3MotionPlayer moc3Motion_;
  Moc3MotionPlayer moc3IdleMotion_;
  bool idleMotionEnabled_ = true;
  std::string moc3IdleMotionId_;
  ParamValues moc3DefaultUiParams_;
  std::vector<float> moc3BasePartOpacities_;
  std::vector<std::vector<Moc3PoseGroupItem>> moc3PoseGroups_;
  std::unordered_map<std::string, float> moc3RestingParams_;
  std::vector<std::string> activeExpressions_;
  std::vector<qitide::LoadedTextureD3D11> moc3Textures_;
  std::vector<Moc3DrawableBinding> moc3Drawables_;
  std::vector<int> moc3SortedDrawables_;
  std::unordered_map<std::string, int> moc3ParamIdToIdx_;
  std::unordered_map<std::string, float> uiCustomParams_;
  std::unordered_map<std::string, float> activeExprCustomParams_;
  float moc3RawOriginX_ = 0.0f;
  float moc3RawOriginY_ = 0.0f;
  float moc3RawPpu_ = 1.0f;
  float moc3CanvasScale_ = 1.0f;
  std::filesystem::path currentMoc3Path_;
  std::filesystem::path currentMoc3PhysicsPath_;
  std::vector<std::filesystem::path> currentMoc3TexturePaths_;
  float moc3LastEvalDt_ = 0.0f;

  bool LoadMoc3Runtime(
      const RigManifest& nextManifest,
      const std::filesystem::path& baseDir,
      std::string* outError);
  void ReleaseMoc3Runtime();
  void UpdateMoc3Deformation(
      const ParamValues& solvedParams,
      float dt,
      float timeSec,
      bool runPhysics,
      const std::unordered_map<std::string, float>* poseExtraParams = nullptr);
  void RenderMoc3Deformed(
      const ViewConfig& view,
      ID3D11RenderTargetView* targetRtv,
      uint32_t width,
      uint32_t height,
      bool cacheAuxTargets,
      bool isObsPass);
  void DrawMoc3MeshRaw(
      const Moc3DrawableBinding& db,
      ID3D11ShaderResourceView* srv,
      float opacity,
      int mode,
      float useClip,
      int blendMode,
      const float mulRgb[3],
      const float scrRgb[3],
      bool useTint);

  // Current render view parameters for DrawPartMesh
  float curCanvasW_ = 996.0f;
  float curCanvasH_ = 1328.0f;
  float curViewportW_ = 1280.0f;
  float curViewportH_ = 720.0f;
  float curZoom_ = 1.0f;
  float curPanX_ = 0.0f;
  float curPanY_ = 0.0f;

  // VTS-style spring-damped dragging camera & inertial drag physics state
  void StepDragCamera(float dt);
  bool smoothCamInitialized_ = false;
  float smoothPanX_ = 0.0f;
  float smoothPanY_ = 0.0f;
  float smoothZoom_ = 1.0f;
  float smoothPanVx_ = 0.0f;
  float smoothPanVy_ = 0.0f;
  float smoothZoomV_ = 0.0f;
  float dragVelX_ = 0.0f;
  float dragVelY_ = 0.0f;
  float dragVelZ_ = 0.0f;
  float dragAccX_ = 0.0f;
  float dragAccY_ = 0.0f;
  float dragTiltZ_ = 0.0f;
  float dragTiltVZ_ = 0.0f;
  float dragTiltY_ = 0.0f;
  float dragTiltVY_ = 0.0f;
  bool dragMotionActive_ = false;
};

}  // namespace langrig
