/**
 * @file Cases.hpp
 * @brief Entry points that register the benchmark cases.
 */
#pragma once

namespace bytespool::benchmarking {

/**
 * @brief Registers the in-memory reader cases.
 * @details A (dataset x chunk size) grid with a no-op callback, plus three cases
 *          that show what typical callbacks add on top.
 */
void registerReaderCases();

/**
 * @brief Registers the reference cases: raw memcpy and a hand-written parser.
 * @details These give the two numbers every reader result is judged against.
 */
void registerBaselineCases();

/**
 * @brief Registers the reader cases that read from a file.
 */
void registerFileCases();

/// Registers every case of the suite.
inline void registerAllCases() {
    registerReaderCases();
    registerBaselineCases();
    registerFileCases();
}

}  // namespace bytespool::benchmarking
