// Standalone Zero-DLL LangRig v1 (.l2rig.json + .psd) -> Live2D Cubism (.moc3 v3 + .model3.json) CLI Exporter.
// Uses headless Direct3D 11 + LangRigEngine::ExportToMoc3 (zero proprietary Cubism SDK required).
//
// Usage:
//   moc3_exporter.exe --input <model.l2rig.json> --out <outDir>
//                     [--id <modelId>] [--name <displayName>] [--atlas-size 2048]
//                     [--no-physics] [--no-expressions] [--no-cdi]

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <d3d11.h>
#include <objbase.h>
#include <windows.h>
#include <wrl/client.h>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

#include <nlohmann/json.hpp>

#include "../src/langrig_engine.hpp"

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace {

std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(std::max(0, n)), L'\0');
  if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
  return out;
}

std::string WideToUtf8(const std::wstring& s) {
  if (s.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<size_t>(std::max(0, n)), '\0');
  if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
  return out;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);

  std::wstring inputPathW;
  std::wstring outDirW;
  langrig::Moc3ExportOptions opts;

  for (int i = 1; i < argc; ++i) {
    const std::wstring arg = argv[i];
    auto nextVal = [&]() -> std::wstring {
      return (i + 1 < argc) ? std::wstring(argv[++i]) : std::wstring();
    };
    if (arg == L"--input" || arg == L"-i") inputPathW = nextVal();
    else if (arg == L"--out" || arg == L"--out-dir" || arg == L"-o") outDirW = nextVal();
    else if (arg == L"--id") opts.modelId = WideToUtf8(nextVal());
    else if (arg == L"--name") opts.modelName = WideToUtf8(nextVal());
    else if (arg == L"--atlas-size") opts.atlasSize = static_cast<uint32_t>(std::max(512, std::stoi(WideToUtf8(nextVal()))));
    else if (arg == L"--no-physics") opts.includePhysics = false;
    else if (arg == L"--no-expressions") opts.includeExpressions = false;
    else if (arg == L"--no-cdi") opts.includeCdi = false;
    else if (arg == L"--no-vtube") opts.includeVtubeJson = false;
    else if (arg == L"--no-idle") opts.includeIdleMotion = false;
    else if (!arg.empty() && arg[0] != L'-' && inputPathW.empty()) inputPathW = arg;
  }

  if (inputPathW.empty() || outDirW.empty()) {
    std::cerr << "Usage: moc3_exporter.exe --input <model.l2rig.json> --out <outDir> "
                 "[--id <id>] [--name <name>] [--atlas-size 2048] [--no-physics] [--no-expressions] [--no-cdi]\n";
    CoUninitialize();
    return 2;
  }

  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
  HRESULT hr = D3D11CreateDevice(
      nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
      D3D11_SDK_VERSION, &device, &fl, &context);
  if (FAILED(hr) || !device) {
    hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &device, &fl, &context);
  }
  if (FAILED(hr) || !device || !context) {
    std::cerr << "Failed to create headless D3D11 device.\n";
    CoUninitialize();
    return 1;
  }

  wchar_t exeBuf[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
  const std::wstring exeDir = fs::path(exeBuf).parent_path().wstring();

  langrig::LangRigEngine engine;
  if (!engine.Initialize(device.Get(), context.Get(), exeDir, 512, 512)) {
    std::cerr << "Failed to initialize LangRigEngine.\n";
    CoUninitialize();
    return 1;
  }

  std::string err;
  if (!engine.LoadModelFromFile(fs::path(inputPathW), &err)) {
    std::cerr << "Failed to load LangRig model: " << err << "\n";
    engine.Shutdown();
    CoUninitialize();
    return 1;
  }

  nlohmann::json report;
  if (!engine.ExportToMoc3(fs::path(outDirW), opts, &report, &err)) {
    std::cerr << "Failed to export .moc3: " << err << "\n";
    engine.Shutdown();
    CoUninitialize();
    return 1;
  }

  std::cout << report.dump(2) << "\n";
  engine.Shutdown();
  CoUninitialize();
  return 0;
}
