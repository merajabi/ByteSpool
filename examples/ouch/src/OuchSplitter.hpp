/**
 * @file OuchSplitter.hpp
 * @brief Umbrella header for the OUCH message splitter.
 *
 * @details Include this file to get everything needed to split framed byte
 *          payloads into complete messages. The implementation is split into
 *          small headers, each with one responsibility:
 *
 *          - splitter/SplitterLimits.hpp    resource bounds
 *          - splitter/SplitterError.hpp     failure categories and ErrorCode mapping
 *          - splitter/SplitterCallbacks.hpp callback concepts
 *          - splitter/FrameScanner.hpp      validates what the framer reports
 *          - splitter/CarryOverStore.hpp    bounded per-stream incomplete bytes
 *          - splitter/MessageSplitter.hpp   the public MessageSplitter class
 *
 *          Existing code that includes "OuchSplitter.hpp" keeps working
 *          unchanged: every name is still in namespace ouch.
 */

#pragma once

#include "splitter/CarryOverStore.hpp"
#include "splitter/FrameScanner.hpp"
#include "splitter/MessageSplitter.hpp"
#include "splitter/SplitterCallbacks.hpp"
#include "splitter/SplitterError.hpp"
#include "splitter/SplitterLimits.hpp"

