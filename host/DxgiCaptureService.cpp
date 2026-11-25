#include "DxgiCaptureService.hpp"

#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

#include <d3dcompiler.h>

namespace {

std::wstring hlslPath() {
    wchar_t modulePath[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, modulePath, MAX_PATH) == 0) {
        throw std::runtime_error("GetModuleFileNameW failed");
    }
    std::wstring path(modulePath);
    const auto slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        throw std::runtime_error("cannot resolve preprocess.hlsl path");
    }
    return path.substr(0, slash + 1) + L"preprocess.hlsl";
}

const char* duplicationError(HRESULT hr) {
    if (hr == DXGI_ERROR_NOT_CURRENTLY_AVAILABLE) {
        return "output is already being captured by another process";
    }
    if (hr == DXGI_ERROR_UNSUPPORTED) {
        return "output does not support desktop duplication";
    }
    if (hr == E_ACCESSDENIED) {
        return "access denied for desktop duplication";
    }
    return "DuplicateOutput failed";
}

} // namespace

DxgiCaptureService::DxgiCaptureService(
    uint32_t adapterIndex,
    uint32_t outputIndex,
    uint32_t roiX,
    uint32_t roiY,
    uint32_t roiWidth,
    uint32_t roiHeight,
    uint32_t matrixWidth,
    uint32_t matrixHeight)
    : adapterIndex_(adapterIndex),
      outputIndex_(outputIndex),
      roiX_(roiX),
      roiY_(roiY),
      roiWidth_(roiWidth),
      roiHeight_(roiHeight),
      matrixWidth_(matrixWidth),
      matrixHeight_(matrixHeight) {}

void DxgiCaptureService::printTopology() const {
    std::printf("DXGI topology:\n");
    for (UINT adapterIndex = 0;; ++adapterIndex) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (factory_->EnumAdapters1(adapterIndex, &adapter) == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        DXGI_ADAPTER_DESC1 adapterDesc{};
        adapter->GetDesc1(&adapterDesc);
        std::printf("  adapter[%u]=%ls\n", adapterIndex, adapterDesc.Description);
        for (UINT outputIndex = 0;; ++outputIndex) {
            Microsoft::WRL::ComPtr<IDXGIOutput> output;
            if (adapter->EnumOutputs(outputIndex, &output) == DXGI_ERROR_NOT_FOUND) {
                break;
            }
            DXGI_OUTPUT_DESC outputDesc{};
            output->GetDesc(&outputDesc);
            const LONG width = outputDesc.DesktopCoordinates.right - outputDesc.DesktopCoordinates.left;
            const LONG height = outputDesc.DesktopCoordinates.bottom - outputDesc.DesktopCoordinates.top;
            std::printf(
                "    output[%u]=%ls %ldx%ld attached=%s\n",
                outputIndex,
                outputDesc.DeviceName,
                width,
                height,
                outputDesc.AttachedToDesktop ? "yes" : "no");
        }
    }
    std::fflush(stdout);
}

void DxgiCaptureService::fail(const char* message, HRESULT hr) {
    failed_ = true;
    if (FAILED(hr)) {
        std::fprintf(stderr, "DxgiCaptureService: %s (hr=0x%08lX)\n", message, static_cast<unsigned long>(hr));
    } else {
        std::fprintf(stderr, "DxgiCaptureService: %s\n", message);
    }
}

uint64_t DxgiCaptureService::nowUs() const {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return static_cast<uint64_t>((now.QuadPart * 1000000.0) / static_cast<double>(qpcFreq_.QuadPart));
}

int DxgiCaptureService::findFreeSlot() const {
    for (int i = 0; i < static_cast<int>(slots_.size()); ++i) {
        if (slots_[static_cast<size_t>(i)].state == SlotState::Free) {
            return i;
        }
    }
    return -1;
}

void DxgiCaptureService::setup() {
    QueryPerformanceFrequency(&qpcFreq_);

    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory_));
    if (FAILED(hr)) {
        throw std::runtime_error("CreateDXGIFactory1 failed");
    }

    printTopology();

    hr = factory_->EnumAdapters1(adapterIndex_, &adapter_);
    if (FAILED(hr)) {
        throw std::runtime_error("DXGI adapter index is not available");
    }

    Microsoft::WRL::ComPtr<IDXGIOutput> output;
    hr = adapter_->EnumOutputs(outputIndex_, &output);
    if (FAILED(hr)) {
        throw std::runtime_error("DXGI output index is not available");
    }
    hr = output.As(&output1_);
    if (FAILED(hr)) {
        throw std::runtime_error("IDXGIOutput1 is not available");
    }

    DXGI_ADAPTER_DESC1 adapterDesc{};
    adapter_->GetDesc1(&adapterDesc);
    DXGI_OUTPUT_DESC outputDesc{};
    output1_->GetDesc(&outputDesc);
    std::printf(
        "using adapter[%u]=%ls output[%u]=%ls\n",
        adapterIndex_,
        adapterDesc.Description,
        outputIndex_,
        outputDesc.DeviceName);
    std::fflush(stdout);

    constexpr D3D_FEATURE_LEVEL kLevels[] = { D3D_FEATURE_LEVEL_11_0 };
    D3D_FEATURE_LEVEL gotLevel{};
    hr = D3D11CreateDevice(
        adapter_.Get(),
        D3D_DRIVER_TYPE_UNKNOWN,
        nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        kLevels,
        1,
        D3D11_SDK_VERSION,
        &device_,
        &gotLevel,
        &context_);
    if (FAILED(hr)) {
        throw std::runtime_error("D3D11CreateDevice failed");
    }

    hr = output1_->DuplicateOutput(device_.Get(), &duplication_);
    if (FAILED(hr)) {
        throw std::runtime_error(duplicationError(hr));
    }

    DXGI_OUTDUPL_DESC duplDesc{};
    duplication_->GetDesc(&duplDesc);
    const uint32_t desktopWidth = duplDesc.ModeDesc.Width;
    const uint32_t desktopHeight = duplDesc.ModeDesc.Height;
    if (desktopWidth == 0 || desktopHeight == 0) {
        throw std::runtime_error("desktop size is zero");
    }
    if (roiWidth_ == 0 || roiHeight_ == 0 ||
        roiX_ >= desktopWidth || roiY_ >= desktopHeight ||
        roiWidth_ > desktopWidth - roiX_ || roiHeight_ > desktopHeight - roiY_) {
        std::fprintf(
            stderr,
            "roi %u,%u %ux%u is outside desktop %ux%u\n",
            roiX_,
            roiY_,
            roiWidth_,
            roiHeight_,
            desktopWidth,
            desktopHeight);
        throw std::runtime_error("roi is outside the selected output");
    }
    captureWidth_ = roiWidth_;
    captureHeight_ = roiHeight_;
    if (matrixWidth_ == 0 || matrixHeight_ == 0) {
        throw std::runtime_error("recognition matrix size is zero");
    }
    groupsX_ = (matrixWidth_ + 15u) / 16u;
    groupsY_ = (matrixHeight_ + 3u) / 4u;
    latest_.width = matrixWidth_;
    latest_.height = matrixHeight_;
    latest_.pixels.assign(static_cast<size_t>(matrixWidth_) * matrixHeight_, 0);
    if (duplDesc.ModeDesc.Format != DXGI_FORMAT_B8G8R8A8_UNORM &&
        duplDesc.ModeDesc.Format != DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) {
        throw std::runtime_error("desktop format is not BGRA8");
    }
    std::printf(
        "capture desktop %ux%u roi %u,%u %ux%u -> %ux%u Gray8\n",
        desktopWidth,
        desktopHeight,
        roiX_,
        roiY_,
        captureWidth_,
        captureHeight_,
        matrixWidth_,
        matrixHeight_);
    std::fflush(stdout);

    D3D11_TEXTURE2D_DESC bgraDesc{};
    bgraDesc.Width = captureWidth_;
    bgraDesc.Height = captureHeight_;
    bgraDesc.MipLevels = 1;
    bgraDesc.ArraySize = 1;
    bgraDesc.Format = duplDesc.ModeDesc.Format;
    bgraDesc.SampleDesc.Count = 1;
    bgraDesc.Usage = D3D11_USAGE_DEFAULT;
    bgraDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    hr = device_->CreateTexture2D(&bgraDesc, nullptr, &gpuBgra_);
    if (FAILED(hr)) {
        throw std::runtime_error("CreateTexture2D BGRA failed");
    }
    hr = device_->CreateShaderResourceView(gpuBgra_.Get(), nullptr, &gpuBgraSrv_);
    if (FAILED(hr)) {
        throw std::runtime_error("CreateShaderResourceView BGRA failed");
    }

    D3D11_TEXTURE2D_DESC grayDesc{};
    grayDesc.Width = matrixWidth_;
    grayDesc.Height = matrixHeight_;
    grayDesc.MipLevels = 1;
    grayDesc.ArraySize = 1;
    grayDesc.Format = DXGI_FORMAT_R8_UNORM;
    grayDesc.SampleDesc.Count = 1;
    grayDesc.Usage = D3D11_USAGE_DEFAULT;
    grayDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    hr = device_->CreateTexture2D(&grayDesc, nullptr, &gpuGray_);
    if (FAILED(hr)) {
        throw std::runtime_error("CreateTexture2D gray failed");
    }
    hr = device_->CreateUnorderedAccessView(gpuGray_.Get(), nullptr, &gpuGrayUav_);
    if (FAILED(hr)) {
        throw std::runtime_error("CreateUnorderedAccessView gray failed");
    }

    D3D11_TEXTURE2D_DESC stagingDesc = grayDesc;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.BindFlags = 0;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    for (auto& slot : slots_) {
        hr = device_->CreateTexture2D(&stagingDesc, nullptr, &slot.texture);
        if (FAILED(hr)) {
            throw std::runtime_error("CreateTexture2D staging failed");
        }
        slot.state = SlotState::Free;
    }

    const std::wstring path = hlslPath();
    Microsoft::WRL::ComPtr<ID3DBlob> code;
    Microsoft::WRL::ComPtr<ID3DBlob> errors;
    hr = D3DCompileFromFile(
        path.c_str(),
        nullptr,
        nullptr,
        "CSMain",
        "cs_5_0",
        D3DCOMPILE_ENABLE_STRICTNESS,
        0,
        &code,
        &errors);
    if (FAILED(hr)) {
        if (errors) {
            std::fprintf(stderr, "%s\n", static_cast<const char*>(errors->GetBufferPointer()));
        }
        throw std::runtime_error("D3DCompileFromFile preprocess.hlsl failed");
    }
    hr = device_->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &computeShader_);
    if (FAILED(hr)) {
        throw std::runtime_error("CreateComputeShader failed");
    }

    D3D11_SAMPLER_DESC samplerDesc{};
    samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
    hr = device_->CreateSamplerState(&samplerDesc, &sampler_);
    if (FAILED(hr)) {
        throw std::runtime_error("CreateSamplerState failed");
    }

    struct ShaderParams {
        uint32_t width;
        uint32_t height;
        uint32_t pad0;
        uint32_t pad1;
    } params{ matrixWidth_, matrixHeight_, 0, 0 };
    D3D11_BUFFER_DESC paramsDesc{};
    paramsDesc.ByteWidth = sizeof(ShaderParams);
    paramsDesc.Usage = D3D11_USAGE_IMMUTABLE;
    paramsDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA paramsData{};
    paramsData.pSysMem = &params;
    hr = device_->CreateBuffer(&paramsDesc, &paramsData, &paramsCb_);
    if (FAILED(hr)) {
        throw std::runtime_error("CreateBuffer shader params failed");
    }
}

void DxgiCaptureService::harvestReadySlots() {
    for (auto& slot : slots_) {
        if (slot.state != SlotState::PendingGpu) {
            continue;
        }

        D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT hr = context_->Map(
            slot.texture.Get(),
            0,
            D3D11_MAP_READ,
            D3D11_MAP_FLAG_DO_NOT_WAIT,
            &mapped);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) {
            continue;
        }
        if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
            fail("DXGI access lost during Map. Host will exit.", hr);
            return;
        }
        if (FAILED(hr)) {
            fail("Map staging failed", hr);
            return;
        }

        const bool take = !hasUnpublished_ || slot.sequence > latest_.sequence;
        if (take) {
            const auto* src = static_cast<const uint8_t*>(mapped.pData);
            for (uint32_t y = 0; y < matrixHeight_; ++y) {
                std::memcpy(
                    latest_.pixels.data() + (static_cast<size_t>(y) * matrixWidth_),
                    src + (static_cast<size_t>(y) * mapped.RowPitch),
                    matrixWidth_);
            }
            latest_.sequence = slot.sequence;
            latest_.captureTimestampUs = slot.captureTimestampUs;
            hasUnpublished_ = true;
        }

        context_->Unmap(slot.texture.Get(), 0);
        slot.state = SlotState::Free;
        slot.sequence = 0;
        slot.captureTimestampUs = 0;
    }
}

bool DxgiCaptureService::tryAcquireAndEnqueue() {
    const int freeIndex = findFreeSlot();
    if (freeIndex < 0) {
        ++stagingBusyTotal_;
        return false;
    }

    DXGI_OUTDUPL_FRAME_INFO info{};
    Microsoft::WRL::ComPtr<IDXGIResource> resource;
    HRESULT hr = duplication_->AcquireNextFrame(0, &info, &resource);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
        return false;
    }
    if (hr == DXGI_ERROR_ACCESS_LOST) {
        fail("DXGI access lost (display mode change or adapter removed). Host will exit.", hr);
        return false;
    }
    if (FAILED(hr)) {
        fail("AcquireNextFrame failed", hr);
        return false;
    }

    struct FrameGuard {
        IDXGIOutputDuplication* duplication = nullptr;
        ~FrameGuard() {
            if (duplication) {
                duplication->ReleaseFrame();
            }
        }
    } guard{ duplication_.Get() };

    ++capturedTotal_;
    ++intervalCaptured_;
    ++nextSequence_;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> src;
    hr = resource.As(&src);
    if (FAILED(hr)) {
        fail("acquired frame is not ID3D11Texture2D", hr);
        return false;
    }

    D3D11_TEXTURE2D_DESC srcDesc{};
    src->GetDesc(&srcDesc);
    if (roiX_ >= srcDesc.Width || roiY_ >= srcDesc.Height ||
        roiWidth_ > srcDesc.Width - roiX_ || roiHeight_ > srcDesc.Height - roiY_) {
        fail("acquired frame does not contain roi");
        return false;
    }

    D3D11_BOX roi{};
    roi.left = roiX_;
    roi.top = roiY_;
    roi.front = 0;
    roi.right = roiX_ + roiWidth_;
    roi.bottom = roiY_ + roiHeight_;
    roi.back = 1;
    context_->CopySubresourceRegion(gpuBgra_.Get(), 0, 0, 0, 0, src.Get(), 0, &roi);
    context_->CSSetShader(computeShader_.Get(), nullptr, 0);
    ID3D11ShaderResourceView* srv = gpuBgraSrv_.Get();
    ID3D11UnorderedAccessView* uav = gpuGrayUav_.Get();
    ID3D11SamplerState* sampler = sampler_.Get();
    context_->CSSetShaderResources(0, 1, &srv);
    context_->CSSetSamplers(0, 1, &sampler);
    context_->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
    ID3D11Buffer* params = paramsCb_.Get();
    context_->CSSetConstantBuffers(0, 1, &params);
    context_->Dispatch(groupsX_, groupsY_, 1);

    ID3D11ShaderResourceView* noneSrv = nullptr;
    ID3D11SamplerState* noneSampler = nullptr;
    ID3D11UnorderedAccessView* noneUav = nullptr;
    ID3D11Buffer* noneCb = nullptr;
    context_->CSSetShaderResources(0, 1, &noneSrv);
    context_->CSSetSamplers(0, 1, &noneSampler);
    context_->CSSetUnorderedAccessViews(0, 1, &noneUav, nullptr);
    context_->CSSetConstantBuffers(0, 1, &noneCb);

    auto& slot = slots_[static_cast<size_t>(freeIndex)];
    context_->CopyResource(slot.texture.Get(), gpuGray_.Get());
    slot.state = SlotState::PendingGpu;
    slot.sequence = nextSequence_;
    slot.captureTimestampUs = nowUs();

    guard.duplication->ReleaseFrame();
    guard.duplication = nullptr;
    context_->Flush();
    return true;
}

bool DxgiCaptureService::loop() {
    if (failed_ || !duplication_) {
        return false;
    }
    harvestReadySlots();
    if (failed_) {
        return false;
    }
    return tryAcquireAndEnqueue();
}

bool DxgiCaptureService::consumeFrame(Gray8Frame& out) {
    if (!hasUnpublished_ || latest_.sequence == 0 || latest_.sequence <= lastConsumedSequence_) {
        return false;
    }
    out = latest_;
    lastConsumedSequence_ = latest_.sequence;
    hasUnpublished_ = false;
    return true;
}

void DxgiCaptureService::shutdown() {
    if (context_) {
        ID3D11ShaderResourceView* noneSrv = nullptr;
        ID3D11SamplerState* noneSampler = nullptr;
        ID3D11UnorderedAccessView* noneUav = nullptr;
        ID3D11Buffer* noneCb = nullptr;
        context_->CSSetShaderResources(0, 1, &noneSrv);
        context_->CSSetSamplers(0, 1, &noneSampler);
        context_->CSSetUnorderedAccessViews(0, 1, &noneUav, nullptr);
        context_->CSSetConstantBuffers(0, 1, &noneCb);
        context_->CSSetShader(nullptr, nullptr, 0);
        context_->ClearState();
        context_->Flush();
    }
    for (auto& slot : slots_) {
        slot.texture.Reset();
        slot.state = SlotState::Free;
    }
    paramsCb_.Reset();
    computeShader_.Reset();
    sampler_.Reset();
    gpuGrayUav_.Reset();
    gpuGray_.Reset();
    gpuBgraSrv_.Reset();
    gpuBgra_.Reset();
    duplication_.Reset();
    context_.Reset();
    device_.Reset();
    output1_.Reset();
    adapter_.Reset();
    factory_.Reset();
}
