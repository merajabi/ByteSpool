#include <bytespool/LengthPrefixedFramer.hpp>
#include <bytespool/MessageView.hpp>
#include <bytespool/SpanSource.hpp>
#include <bytespool/StreamReader.hpp>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <vector>

// ---------------------------------------------------------------------------
// Step 1: describe the packets.
// A Field says: "this value has this type and starts at this byte offset".
// ---------------------------------------------------------------------------

// Fields every packet has
using LengthField = bytespool::Field<std::uint16_t, 0>;  // bytes 0-1
using TypeField   = bytespool::Field<std::uint8_t, 2>;   // byte 2

// Fields that only some packets have
using PingSequence     = bytespool::Field<std::uint32_t, 3>;  // bytes 3-6
using TemperatureValue = bytespool::Field<std::int16_t, 3>;   // bytes 3-4
using TextBody         = bytespool::CharField<3, 8>;          // bytes 3-10

// A Layout lists the fields a packet type is allowed to read.
// MessageView will refuse to read anything that is not in the Layout.
using HeaderLayout      = bytespool::Layout<TypeField>;
using PingLayout        = bytespool::Layout<TypeField, PingSequence>;
using TemperatureLayout = bytespool::Layout<TypeField, TemperatureValue>;
using TextLayout        = bytespool::Layout<TypeField, TextBody>;

// ---------------------------------------------------------------------------
// Step 2: tell the library how to cut the byte stream into packets.
// Arguments: which field holds the length, header size (2 bytes),
// biggest allowed packet (64 bytes), and what the length counts.
// PayloadOnly = the length does NOT include the 2 length bytes themselves.
// ---------------------------------------------------------------------------
using PacketFramer = bytespool::LengthPrefixedFramer<
    LengthField, 2, 64, bytespool::LengthMeaning::PayloadOnly>;

using Reader = bytespool::StreamReader<bytespool::SpanSource, PacketFramer>;

// Small helper: turn a list of numbers into bytes.
std::vector<std::byte> toBytes(std::initializer_list<unsigned int> aValues) {
    std::vector<std::byte> result;
    for (unsigned int value : aValues) {
        result.push_back(static_cast<std::byte>(value));
    }
    return result;
}

int main() {
    // -----------------------------------------------------------------------
    // Step 3: some binary data (normally this comes from a file).
    // -----------------------------------------------------------------------
    const std::vector<std::byte> input = toBytes({
        // Ping: length=5, type 'P', sequence = 0x00000102 = 258
        0x00, 0x05, 'P', 0x00, 0x00, 0x01, 0x02,

        // Temperature: length=3, type 'T', value = 0xFFFE = -2
        0x00, 0x03, 'T', 0xFF, 0xFE,

        // Message: length=9, type 'M', text "HELLO   "
        0x00, 0x09, 'M', 'H', 'E', 'L', 'L', 'O', ' ', ' ', ' ',

        // A packet type we did not define: length=2, type 'X'
        0x00, 0x02, 'X', 0x00,
    });

    // -----------------------------------------------------------------------
    // Step 4: create the reader.
    // The chunk size (8) is how many bytes it asks the source for at once.
    // The results are the same for any chunk size.
    // -----------------------------------------------------------------------
    Reader reader{
        bytespool::SpanSource{input},
        PacketFramer{},
        bytespool::ReaderConfig{8}};

    // -----------------------------------------------------------------------
    // Step 5: say what to do with each complete packet.
    // The reader calls this once per packet. aFrame holds the bytes of ONE
    // whole packet. It is only valid inside this function, so copy anything
    // you need to keep.
    // -----------------------------------------------------------------------
    auto onFrame = [](bytespool::Bytes aFrame, const bytespool::FrameInfo& aInfo)
        -> bytespool::FrameOutcome {

        // Read just the type byte first, to find out what kind of packet this is.
        const auto header = bytespool::MessageView<HeaderLayout>::create(aFrame);
        if (!header) {
            return std::unexpected(bytespool::FrameFailure::MessageTooShort);
        }
        const std::uint8_t type = header->get<TypeField>();

        std::cout << "packet " << aInfo.myIndex
                  << " at byte " << aInfo.myByteOffset << ": ";

        switch (type) {
            case 'P': {
                // create() checks the packet is long enough for this layout
                const auto ping = bytespool::MessageView<PingLayout>::create(aFrame);
                if (!ping) {
                    return std::unexpected(bytespool::FrameFailure::MessageTooShort);
                }
                std::cout << "Ping, sequence = " << ping->get<PingSequence>() << "\n";
                break;
            }
            case 'T': {
                const auto temperature =
                    bytespool::MessageView<TemperatureLayout>::create(aFrame);
                if (!temperature) {
                    return std::unexpected(bytespool::FrameFailure::MessageTooShort);
                }
                std::cout << "Temperature = "
                          << temperature->get<TemperatureValue>() << "\n";
                break;
            }
            case 'M': {
                const auto text = bytespool::MessageView<TextLayout>::create(aFrame);
                if (!text) {
                    return std::unexpected(bytespool::FrameFailure::MessageTooShort);
                }
                // CharField removes the trailing spaces for us
                std::cout << "Message = \"" << text->get<TextBody>() << "\"\n";
                break;
            }
            default:
                // Tell the reader about a problem with this packet.
                // It goes to the error callback below.
                std::cout << "unknown type '" << static_cast<char>(type) << "'\n";
                return std::unexpected(bytespool::FrameFailure::UnknownType);
        }

        return bytespool::FrameAction::Continue;  // keep reading
    };

    // -----------------------------------------------------------------------
    // Step 6: say what to do when something goes wrong.
    // Returning Continue means "keep going if that is possible".
    // Serious errors (a broken length field, for example) stop the run anyway.
    // -----------------------------------------------------------------------
    auto onError = [](const bytespool::ErrorContext& aError) {
        if (aError.myCode == bytespool::ErrorCode::UnknownType) {
            std::cout << "  -> error: unknown packet type, frame "
                      << aError.myFrameIndex << ", byte offset "
                      << aError.myByteOffset << "\n";
        } else {
            std::cout << "  -> some other error\n";
        }
        return bytespool::ErrorAction::Continue;
    };

    // -----------------------------------------------------------------------
    // Step 7: run. It returns a summary of what happened.
    // -----------------------------------------------------------------------
    const bytespool::RunSummary summary = reader.run(onFrame, onError);

    std::cout << "\nframes read:    " << summary.myFrames << "\n"
              << "bytes consumed: " << summary.myBytesConsumed << "\n"
              << "errors:         " << summary.myErrors << "\n"
              << "trailing bytes: " << summary.myTrailingBytes << "\n"
              << "finished cleanly: "
              << (summary.myStatus == bytespool::RunStatus::CompletedEof ? "yes" : "no")
              << "\n";
}
