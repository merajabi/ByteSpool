/**
 * @file Dataset.hpp
 * @brief Deterministic generated input data for the benchmarks.
 *
 * @details Datasets are generated once, on first use, and cached for the
 *          lifetime of the process. Generation is deterministic, so every run
 *          processes exactly the same bytes.
 */
#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace bytespool::benchmarking {

/**
 * @brief Selects one of the three generated input datasets.
 * @details SmallFixed stresses per-frame overhead, LargeFixed stresses bulk
 *          copying, and Mixed (random sizes) is the most realistic.
 */
enum class DatasetKind { SmallFixed, LargeFixed, Mixed };

/// Every dataset kind, in the order used when registering benchmarks.
inline constexpr std::array<DatasetKind, 3> AllDatasetKinds{
    DatasetKind::SmallFixed, DatasetKind::LargeFixed, DatasetKind::Mixed};

/**
 * @brief Generated input bytes plus the expected frame count and a label.
 * @details The frame count lets every benchmark verify that the reader really
 *          delivered all frames, so a broken reader cannot look fast.
 */
struct Dataset {
    std::vector<std::byte> myBytes;  ///< The complete input stream.
    std::size_t myFrameCount{0};     ///< Number of frames in myBytes.
    std::string myName;              ///< Short label, also used in benchmark names.
};

/**
 * @brief Short stable name of a dataset, used in benchmark names and labels.
 * @param[in] aKind Dataset selector.
 * @return For example "small-32B". Never changes between runs; changing it
 *         breaks comparison with older result files.
 */
[[nodiscard]] std::string_view datasetName(DatasetKind aKind) noexcept;

/**
 * @brief Human-readable description of how a dataset is generated.
 * @param[in] aKind Dataset selector.
 * @return For example "fixed frames, payload=32 bytes". Stored in the result
 *         file so a change in generation is visible when comparing runs.
 */
[[nodiscard]] std::string datasetSpecification(DatasetKind aKind);

/**
 * @brief Returns the cached dataset of the requested kind, generating it on first use.
 * @param[in] aKind Dataset selector.
 * @return Reference valid for the lifetime of the process.
 * @note Generating all three takes a moment and about 192 MiB of memory, so
 *       datasets that no selected benchmark needs are never generated.
 */
[[nodiscard]] const Dataset& datasetFor(DatasetKind aKind);

}  // namespace bytespool::benchmarking
