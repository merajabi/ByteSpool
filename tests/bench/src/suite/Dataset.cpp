/**
 * @file Dataset.cpp
 * @brief Implementation of the deterministic benchmark dataset generators.
 */
#include "suite/Dataset.hpp"

#include "suite/SuiteConfig.hpp"

#include <cstdint>
#include <random>
#include <string>
#include <utility>

namespace bytespool::benchmarking {
namespace {

constexpr std::size_t SmallPayloadBytes = 32U;
constexpr std::size_t LargePayloadBytes = 4096U;
constexpr std::size_t MixedMinPayloadBytes = 13U;
constexpr std::size_t MixedMaxPayloadBytes = 82U;
constexpr std::uint32_t MixedSeed = 0xB17EU;

/**
 * @brief Appends one length-prefixed frame to a dataset buffer.
 * @param[in,out] aOutput Destination vector.
 * @param[in] aPayloadSize Payload byte count (must fit in uint16_t).
 * @param[in] aFrameIndex Index used to vary payload bytes between frames.
 * @note Payload values follow (aFrameIndex + index * 17) & 0xFF, so the data is
 *       deterministic and non-uniform (it cannot be compressed away or
 *       special-cased by the hardware).
 */
void appendFrame(std::vector<std::byte>& aOutput, std::size_t aPayloadSize,
                 std::size_t aFrameIndex) {
    const auto length = static_cast<std::uint16_t>(aPayloadSize);
    aOutput.push_back(static_cast<std::byte>((length >> 8U) & 0xFFU));
    aOutput.push_back(static_cast<std::byte>(length & 0xFFU));
    for (std::size_t index = 0; index < aPayloadSize; ++index) {
        const auto value = static_cast<unsigned int>((aFrameIndex + index * 17U) & 0xFFU);
        aOutput.push_back(static_cast<std::byte>(value));
    }
}

/**
 * @brief Builds a dataset of equal-sized frames totalling about TargetInputBytes.
 * @param[in] aPayloadSize Payload byte count for every frame.
 * @param[in] aName Dataset label.
 * @return Generated dataset with the exact frame count recorded.
 */
Dataset makeFixedDataset(std::size_t aPayloadSize, std::string aName) {
    const std::size_t frameSize = FrameHeaderSize + aPayloadSize;
    const std::size_t frameCount = (TargetInputBytes + frameSize - 1U) / frameSize;

    Dataset dataset;
    dataset.myBytes.reserve(frameCount * frameSize);
    dataset.myFrameCount = frameCount;
    dataset.myName = std::move(aName);
    for (std::size_t index = 0; index < frameCount; ++index) {
        appendFrame(dataset.myBytes, aPayloadSize, index);
    }
    return dataset;
}

/**
 * @brief Builds a dataset of pseudo-random frame sizes totalling about 64 MiB.
 * @return Deterministic mixed dataset: payloads of 13..82 bytes (similar to
 *         real exchange messages) from a fixed-seed mt19937.
 * @par Why this matters
 * Uniform frames let the reader align reads to frame boundaries by accident.
 * Mixed sizes force frames to straddle chunk boundaries, as real traffic does.
 * @note std::mt19937 is fully specified by the C++ standard, but
 *       std::uniform_int_distribution is not, so the exact sizes can differ
 *       between standard libraries. The standard library name is recorded in
 *       the result file so such differences are visible.
 */
Dataset makeMixedDataset() {
    Dataset dataset;
    dataset.myBytes.reserve(TargetInputBytes + MaxFrameSize);
    dataset.myName = std::string{datasetName(DatasetKind::Mixed)};
    std::mt19937 generator{MixedSeed};
    std::uniform_int_distribution<std::size_t> payloadLength{
        MixedMinPayloadBytes, MixedMaxPayloadBytes};

    while (dataset.myBytes.size() < TargetInputBytes) {
        appendFrame(dataset.myBytes, payloadLength(generator), dataset.myFrameCount);
        ++dataset.myFrameCount;
    }
    return dataset;
}

}  // namespace

std::string_view datasetName(DatasetKind aKind) noexcept {
    switch (aKind) {
        case DatasetKind::SmallFixed: return "small-32B";
        case DatasetKind::LargeFixed: return "large-4096B";
        case DatasetKind::Mixed: return "mixed-seed-0xB17E";
    }
    return "unknown";
}

std::string datasetSpecification(DatasetKind aKind) {
    switch (aKind) {
        case DatasetKind::SmallFixed:
            return "fixed frames, payload=" + std::to_string(SmallPayloadBytes) + " bytes";
        case DatasetKind::LargeFixed:
            return "fixed frames, payload=" + std::to_string(LargePayloadBytes) + " bytes";
        case DatasetKind::Mixed:
            return "random frames, payload=" + std::to_string(MixedMinPayloadBytes) + ".." +
                   std::to_string(MixedMaxPayloadBytes) +
                   " bytes, mt19937 + uniform_int_distribution";
    }
    return "unknown";
}

const Dataset& datasetFor(DatasetKind aKind) {
    static const Dataset small =
        makeFixedDataset(SmallPayloadBytes, std::string{datasetName(DatasetKind::SmallFixed)});
    static const Dataset large =
        makeFixedDataset(LargePayloadBytes, std::string{datasetName(DatasetKind::LargeFixed)});
    static const Dataset mixed = makeMixedDataset();

    switch (aKind) {
        case DatasetKind::SmallFixed: return small;
        case DatasetKind::LargeFixed: return large;
        case DatasetKind::Mixed: return mixed;
    }
    return mixed;
}

}  // namespace bytespool::benchmarking
