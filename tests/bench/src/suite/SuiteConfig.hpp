/**
 * @file SuiteConfig.hpp
 * @brief The fixed parameters of the ByteSpool benchmark suite.
 *
 * @details Everything that defines "what is being measured" lives here: the
 *          frame format, the dataset size, the chunk sizes tried, and how many
 *          times each case is repeated. Keeping these in one place means two
 *          result files are comparable as long as this header did not change.
 *          The values are also written into every result file (see
 *          RunContext.cpp), so tools can detect a configuration change.
 */
#pragma once

#include <bytespool/Field.hpp>
#include <bytespool/LengthPrefixedFramer.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace bytespool::benchmarking {

/**
 * @brief Two-byte big-endian length field at offset 0 of every generated frame.
 * @details The frame layout is `[length:2][payload:length]`, and the length
 *          counts the payload only (LengthMeaning::PayloadOnly).
 */
using LengthField = bytespool::Field<std::uint16_t, 0>;

/// Layout exposing only the length field; used by callbacks that read it through MessageView.
using FrameHeaderLayout = bytespool::Layout<LengthField>;

/// Size in bytes of the fixed frame header (just the length field).
inline constexpr std::size_t FrameHeaderSize = 2U;

/// Largest frame the benchmark framer accepts, header included.
inline constexpr std::size_t MaxFrameSize = 8192U;

/// Framer used by every reader case, so framing cost is identical across cases.
using ReaderFramer = bytespool::LengthPrefixedFramer<
    LengthField, FrameHeaderSize, MaxFrameSize, bytespool::LengthMeaning::PayloadOnly>;

/**
 * @brief Target input size (64 MiB) for every generated dataset.
 * @note Large enough to amortise setup and to exceed typical CPU caches, so the
 *       throughput numbers are not just measuring L2/L3 bandwidth.
 */
inline constexpr std::size_t TargetInputBytes = 64U * 1024U * 1024U;

/**
 * @brief Chunk sizes exercised by the in-memory reader cases.
 * @details Range spans 4 KiB to 1 MiB. 4098 is deliberately not a power of two:
 *          it equals one large-dataset frame (4096 payload + 2 header), so the
 *          reader never has leftover bytes between reads. Comparing it with 4096
 *          exposes the cost of compacting leftover bytes.
 */
inline constexpr std::array<std::size_t, 6> ReaderChunks{
    4096U, 4098U, 16U * 1024U, 64U * 1024U, 256U * 1024U, 1024U * 1024U};

/**
 * @brief Chunk sizes exercised by the file-backed reader cases.
 * @details A smaller set than ReaderChunks because system-call and page-cache
 *          cost already dominates, and tiny chunks add little information.
 */
inline constexpr std::array<std::size_t, 4> FileChunks{
    16U * 1024U, 64U * 1024U, 256U * 1024U, 1024U * 1024U};

/// Chunk size used by the callback-cost cases (field read, std::function, checksum).
inline constexpr std::size_t CallbackChunkSize = 64U * 1024U;

/// How often each case is repeated; the median of the repetitions is what gets compared.
inline constexpr int RepetitionCount = 5;

/// Version of the result-file contents. Increase it when names or counters change meaning.
inline constexpr const char* ResultsSchemaVersion = "1";

}  // namespace bytespool::benchmarking
