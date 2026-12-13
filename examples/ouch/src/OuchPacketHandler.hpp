/**
 * @file OuchPacketHandler.hpp
 * @brief Adapts packet frames to stream-aware OUCH message dispatch.
 *
 * @details Parses the OUCH packet header (stream id + payload), feeds the
 *          payload into a per-stream MessageSplitter, and dispatches each
 *          reassembled message with MessageContext{streamId}. Also fixes the
 *          PacketSplitter alias used for that reassembly.
 *
 * @note Splitter and dispatch failures surface inside the packet callback,
 *       where StreamReader::OnError cannot see them, so they are recorded into
 *       MessageErrorCounts here. Counters saturate instead of wrapping.
 */

#pragma once

#include "OuchLayouts.hpp"
#include "OuchSplitter.hpp"
#include "OuchTypes.hpp"

#include <bytespool/Error.hpp>
#include <bytespool/MessageView.hpp>
#include <bytespool/StreamReader.hpp>
#include <bytespool/Types.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>

namespace ouch {

/**
 * @brief Packet-level splitter alias using the OUCH message framer.
 *
 * Specializes MessageSplitter with MessageFramer so one instance can reassemble
 * per-stream OUCH messages from packet payload fragments.
 */
using PacketSplitter = MessageSplitter<MessageFramer>;

/**
 * @brief Adapts packet reader callbacks to stream-aware OUCH message dispatch.
 *
 * Parses each packet header, extracts stream id + payload, then feeds payload to
 * PacketSplitter. Complete messages are dispatched with MessageContext{streamId}.
 *
 * Error accounting rationale:
 * - Dispatch/splitter errors happen inside this packet callback, so
 *   StreamReader::OnError cannot observe them. They are counted here into
 *   MessageErrorCounts to keep accounting complete.
 * - recordError() saturates counters at max(size_t) to avoid wraparound.
 *
 * Lifetime/ownership contract:
 * - Holds references to splitter, dispatcher, and error-count storage.
 * - All referenced objects must outlive this PacketHandler.
 * - No ownership transfer; caller controls object lifetimes.
 *
 * Exception behavior:
 * - operator() itself does not throw; it returns FrameOutcome.
 * - Exceptions thrown by splitter/dispatcher callbacks propagate to caller
 *   (none are caught here). recordError/recordSplitterError are noexcept.
 */
class PacketHandler {
public:
    /**
     * @brief Construct handler bound to external processing state.
     * @param aSplitter Reassembles fragmented message bytes per stream.
     * @param aDispatcher Dispatches complete messages by type code.
     * @param aErrorCounts Error-code histogram storage (indexed by ErrorCode).
     *
     * Lifetime: references are stored; all arguments must outlive this object.
     * Exception behavior: noexcept; no allocation or throwing work.
     */
    PacketHandler(PacketSplitter& aSplitter, MessageDispatcher& aDispatcher,
                  MessageErrorCounts& aErrorCounts) noexcept
        : mySplitter(aSplitter), myDispatcher(aDispatcher), myErrorCounts(aErrorCounts) {}

    /**
     * @brief Handle one packet frame from StreamReader.
     *
     * Reads PacketHeaderLayout from frame start. On malformed/short header returns
     * unexpected(FrameFailure::MessageTooShort). Otherwise feeds payload
     * (aFrame minus PacketHeaderSize) into splitter for streamId.
     *
     * Dispatch callback: on dispatcher failure, records dispatch error code.
     * Splitter error callback: maps SplitterError to bytespool::ErrorCode and records it.
     *
     * @param aFrame Raw packet bytes (header + payload).
     * @param aInfo Frame metadata from reader (unused).
     * @return FrameAction::Continue on processed packet; unexpected failure on header parse error.
     *
     * Exception behavior: no local throws; callback exceptions propagate.
     */
    [[nodiscard]] bytespool::FrameOutcome operator()(
        bytespool::Bytes aFrame, const bytespool::FrameInfo& aInfo) {
        static_cast<void>(aInfo);
        const auto header = bytespool::MessageView<PacketHeaderLayout>::create(aFrame);
        if (!header) {
            return std::unexpected(bytespool::FrameFailure::MessageTooShort);
        }

        const std::uint16_t streamId = header->template get<StreamIdField>();
        const bytespool::Bytes payload = aFrame.subspan(PacketHeaderSize);

        mySplitter.feed(
            streamId, payload,
            [this, streamId](bytespool::Bytes aMessage) {
                const auto result = myDispatcher.dispatch(
                    MessageContext{streamId}, aMessage);
                if (!result) {
                    recordError(result.error());
                }
            },
            [this](SplitterError aError) {
                recordSplitterError(aError);
            });

        return bytespool::FrameAction::Continue;
    }

private:
    /**
     * @brief Increment error counter for a bytespool error code.
     * @param aCode Error code index into MessageErrorCounts.
     *
     * Bounds/saturation: ignores out-of-range index; saturates at max(size_t)
     * (no increment once saturated). No throw.
     */
    void recordError(bytespool::ErrorCode aCode) noexcept {
        const auto index = static_cast<std::size_t>(aCode);
        if (index < myErrorCounts.size() &&
            myErrorCounts[index] != std::numeric_limits<std::size_t>::max()) {
            ++myErrorCounts[index];
        }
    }

    /**
     * @brief Translate SplitterError to bytespool::ErrorCode and record it.
     * @param aError Splitter failure category.
     *
     * Mapping:
     * - FrameTooLarge -> ErrorCode::FrameTooLarge
     * - FrameTooShort -> ErrorCode::FrameTooShort
     * - InvalidFramerResult -> ErrorCode::InvalidFramerResult
     * - BufferLimitExceeded/TooManyStreams -> ErrorCode::LimitExceeded
     *
     * Rationale: collapse resource-limit splitter failures into one accounting bucket.
     * No throw.
     */
    void recordSplitterError(SplitterError aError) noexcept {
        switch (aError) {
            case SplitterError::FrameTooLarge:
                recordError(bytespool::ErrorCode::FrameTooLarge);
                break;
            case SplitterError::FrameTooShort:
                recordError(bytespool::ErrorCode::FrameTooShort);
                break;
            case SplitterError::InvalidFramerResult:
                recordError(bytespool::ErrorCode::InvalidFramerResult);
                break;
            case SplitterError::BufferLimitExceeded:
            case SplitterError::TooManyStreams:
                recordError(bytespool::ErrorCode::LimitExceeded);
                break;
        }
    }

    /// @brief Splitter reference; must outlive handler.
    PacketSplitter& mySplitter;
    /// @brief Dispatcher reference; must outlive handler.
    MessageDispatcher& myDispatcher;
    /// @brief Error histogram reference; must outlive handler.
    MessageErrorCounts& myErrorCounts;
};

}  // namespace ouch
