#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "langrig_types.hpp"

namespace langrig {

struct ShaderSampleInfo {
  std::string id;
  std::string name;
  std::string description;
  std::string path;
  std::array<std::string, 4> paramLabels = {"Param 0", "Param 1", "Param 2", "Param 3"};
  std::array<float, 4> defaultParams = {0.5f, 0.5f, 0.5f, 0.5f};
};

/**
 * Ultra-lightweight Direct3D 11 Post-Processing & Custom Hot-Reloadable HLSL Pipeline.
 *
 * Design guarantees:
 *  - ZERO overhead & ZERO intermediate VRAM when disabled (bypasses directly to targetRtv).
 *  - Fullscreen triangle via SV_VertexID (zero vertex/index buffers).
 *  - Optional 1/4-resolution separable Gaussian bloom allocated lazily ONLY when bloomIntensity > 0.
 *  - Premultiplied alpha & OBS transparent backdrop safe (glow/outline emit proper alpha).
 *  - Supports live hot-reloadable custom `.hlsl` Pixel Shaders with non-fatal compile error reporting.
 */
class PostFxPipeline {
 public:
  struct TargetSet {
    uint32_t w = 0;
    uint32_t h = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> sceneTex;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> sceneRtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sceneSrv;

    uint32_t bloomW = 0;
    uint32_t bloomH = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> bloomTexA;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> bloomRtvA;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> bloomSrvA;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> bloomTexB;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> bloomRtvB;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> bloomSrvB;
  };

  struct ActivePass {
    bool active = false;
    ID3D11RenderTargetView* sceneRtv = nullptr;
    TargetSet* targets = nullptr;
    std::unique_ptr<TargetSet> ownedTransient;
  };

  PostFxPipeline() = default;
  ~PostFxPipeline() { Shutdown(); }

  bool Initialize(
      ID3D11Device* device,
      ID3D11DeviceContext* context,
      const std::filesystem::path& exeDir);
  void Shutdown();

  // Applies preset defaults when `preset` changes (except "custom"), compiles custom shader if set.
  bool SetConfig(const PostFxConfig& cfg, std::string* outError = nullptr);
  bool PatchFromJson(const nlohmann::json& patch, std::string* outError = nullptr);
  const PostFxConfig& GetConfig() const { return cfg_; }

  bool ReloadCustomShader(std::string* outError = nullptr);
  bool CheckHotReload();

  bool IsActive(bool isObsPass) const;
  bool NeedsBloom() const;

  bool BeginSceneCapture(
      uint32_t width,
      uint32_t height,
      bool cacheTargets,
      bool isObsPass,
      ActivePass& outPass);

  void EndAndComposite(
      ActivePass& pass,
      ID3D11RenderTargetView* finalTargetRtv,
      bool transparentBg,
      float elapsedSec);

  std::vector<ShaderSampleInfo> DiscoverSamples() const;
  nlohmann::json GetStatusJson() const;
  uint64_t GetAllocatedVramBytes() const;
  void ReleaseUnusedTargets(uint32_t keepW1, uint32_t keepH1, uint32_t keepW2, uint32_t keepH2);

  static void ApplyPresetDefaults(const std::string& preset, PostFxConfig& cfg);

 private:
  bool CreatePipelineObjects();
  bool EnsureTargetSet(TargetSet& ts, uint32_t w, uint32_t h, bool needBloom);
  void ReleaseTargets();
  bool CompileCustomShaderFromPath(const std::filesystem::path& shaderPath, std::string* outError);
  std::filesystem::path ResolveShaderPath(const std::string& rawPath) const;
  std::filesystem::path ResolveSamplesDir() const;
  static ShaderSampleInfo ParseSampleMetadata(const std::filesystem::path& path);

  ID3D11Device* device_ = nullptr;
  ID3D11DeviceContext* context_ = nullptr;
  std::filesystem::path exeDir_;

  PostFxConfig cfg_;

  // Shared GPU states & built-in shaders
  Microsoft::WRL::ComPtr<ID3D11VertexShader> fullscreenVs_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> bloomExtractPs_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> bloomBlurPs_;
  Microsoft::WRL::ComPtr<ID3D11PixelShader> uberPostPs_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> postCb_;
  Microsoft::WRL::ComPtr<ID3D11Buffer> blurCb_;
  Microsoft::WRL::ComPtr<ID3D11SamplerState> samplerClamp_;
  Microsoft::WRL::ComPtr<ID3D11RasterizerState> rastState_;
  Microsoft::WRL::ComPtr<ID3D11BlendState> blendReplace_;
  Microsoft::WRL::ComPtr<ID3D11BlendState> blendAlphaOver_;
  Microsoft::WRL::ComPtr<ID3D11DepthStencilState> dsDisabled_;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> zeroTex_;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> zeroSrv_;

  // Hot-reloadable custom HLSL Pixel Shader
  Microsoft::WRL::ComPtr<ID3D11PixelShader> customPs_;
  std::filesystem::path resolvedCustomPath_;
  std::filesystem::file_time_type lastCustomWriteTime_{};
  std::string customShaderName_;
  std::string customShaderError_;
  std::array<std::string, 4> customParamLabels_ = {"Param 0", "Param 1", "Param 2", "Param 3"};
  uint32_t customShaderReloadCount_ = 0;

  // 2-slot persistent intermediate target pool (Stage + OBS; allocated strictly on demand!)
  std::array<TargetSet, 2> targetPool_{};
  size_t nextEvictSlot_ = 0;
};

}  // namespace langrig
