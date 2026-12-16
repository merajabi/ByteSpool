/**
 * @file bytespool.hpp
 * @brief Umbrella header exposing the complete ByteSpool public interface.
 *
 * @details Included by consumers that want the framing pipeline without
 *          tracking individual headers. Include order is not significant; every
 *          header maintains its own include dependencies.
 *
 * @par Layers, from lowest to highest
 * - Types, Error       — byte spans, error codes, severities.
 * - Field, Endian      — field descriptors, layouts, byte-order traits.
 * - FieldCodec, MessageView — typed decoding over a validated layout.
 * - FramerPolicy, LengthPrefixedFramer — frame boundary detection.
 * - Source, SpanSource, FileSource — byte input.
 * - StreamBuffer, StreamReader — buffering and the end-to-end pipeline.
 */

#pragma once

#include "bytespool/Callbacks.hpp"
#include "bytespool/ChunkReader.hpp"
#include "bytespool/Dispatcher.hpp"
#include "bytespool/Endian.hpp"
#include "bytespool/Error.hpp"
#include "bytespool/ErrorReporter.hpp"
#include "bytespool/FieldCodec.hpp"
#include "bytespool/Field.hpp"
#include "bytespool/FileSource.hpp"
#include "bytespool/FrameProcessor.hpp"
#include "bytespool/FramerPolicy.hpp"
#include "bytespool/GuardedInvoke.hpp"
#include "bytespool/LengthPrefixedFramer.hpp"
#include "bytespool/MessageView.hpp"
#include "bytespool/ReaderConfig.hpp"
#include "bytespool/RunRecorder.hpp"
#include "bytespool/RunSummary.hpp"
#include "bytespool/Source.hpp"
#include "bytespool/SpanSource.hpp"
#include "bytespool/StreamBuffer.hpp"
#include "bytespool/StreamReader.hpp"
#include "bytespool/Types.hpp"

