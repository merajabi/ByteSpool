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

using PacketSplitter = MessageSplitter<MessageFramer>;

// Adapts the packet-level reader callback to the stream-aware message layer.
// Individual message errors are counted here because they occur inside one
// packet callback and are not visible to StreamReader::OnError.
class PacketHandler {
public:
    PacketHandler(PacketSplitter& aSplitter, MessageDispatcher& aDispatcher,
                  MessageErrorCounts& aErrorCounts) noexcept
        : mySplitter(aSplitter), myDispatcher(aDispatcher), myErrorCounts(aErrorCounts) {}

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
    void recordError(bytespool::ErrorCode aCode) noexcept {
        const auto index = static_cast<std::size_t>(aCode);
        if (index < myErrorCounts.size() &&
            myErrorCounts[index] != std::numeric_limits<std::size_t>::max()) {
            ++myErrorCounts[index];
        }
    }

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

    PacketSplitter& mySplitter;
    MessageDispatcher& myDispatcher;
    MessageErrorCounts& myErrorCounts;
};

}  // namespace ouch
