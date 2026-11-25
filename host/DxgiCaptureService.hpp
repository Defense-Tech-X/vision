#pragma once

#include "common/SharedFrame.hpp"

#include <array>
#include <cstdint>

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

class DxgiCaptureService {
public:
    DxgiCaptureService(
        uint32_t adapterIndex,
        uint32_t outputIndex,
        uint32_t roiX,
        uint32_t roiY,
        uint32_t roiWidth,
        uint32_t roiHeight,
        uint32_t matrixWidth,
        uint32_t matrixHeight);

    void setup();
    bool loop();
    void shutdown();

    bool consumeFrame(Gray8Frame& out);
    bool failed() const { return failed_; }

    uint32_t captureWidth() const { return captureWidth_; }
    uint32_t captureHeight() const { return captureHeight_; }
    uint32_t matrixWidth() const { return matrixWidth_; }
    uint32_t matrixHeight() const { return matrixHeight_; }
    uint64_t capturedTotal() const { return capturedTotal_; }
    uint64_t intervalCaptured() const { return intervalCaptured_; }
    uint64_t stagingBusyTotal() const { return stagingBusyTotal_; }
    void resetIntervalCounters() { intervalCaptured_ = 0; }

private:
    enum class SlotState { Free, PendingGpu };

    struct StagingSlot {
        SlotState state = SlotState::Free;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        uint64_t sequence = 0;
        uint64_t captureTimestampUs = 0;
    };

    void printTopology() const;
    void harvestReadySlots();
    bool tryAcquireAndEnqueue();
    void fail(const char* message, HRESULT hr = S_OK);
    uint64_t nowUs() const;
    int findFreeSlot() const;

    static constexpr size_t kGpuStagingSlots = 3;

    uint32_t adapterIndex_ = 0;
    uint32_t outputIndex_ = 0;
    uint32_t roiX_ = 0;
    uint32_t roiY_ = 0;
    uint32_t roiWidth_ = 0;
    uint32_t roiHeight_ = 0;
    uint32_t captureWidth_ = 0;
    uint32_t captureHeight_ = 0;
    uint32_t matrixWidth_ = 0;
    uint32_t matrixHeight_ = 0;
    uint32_t groupsX_ = 0;
    uint32_t groupsY_ = 0;

    Microsoft::WRL::ComPtr<IDXGIFactory1> factory_;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter_;
    Microsoft::WRL::ComPtr<IDXGIOutput1> output1_;
    Microsoft::WRL::ComPtr<IDXGIOutputDuplication> duplication_;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> gpuBgra_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> gpuBgraSrv_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> gpuGray_;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> gpuGrayUav_;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> computeShader_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> paramsCb_;
    std::array<StagingSlot, kGpuStagingSlots> slots_{};

    Gray8Frame latest_{};
    bool hasUnpublished_ = false;
    uint64_t lastConsumedSequence_ = 0;
    uint64_t nextSequence_ = 0;
    uint64_t capturedTotal_ = 0;
    uint64_t intervalCaptured_ = 0;
    uint64_t stagingBusyTotal_ = 0;
    bool failed_ = false;
    LARGE_INTEGER qpcFreq_{};
};
