# OUCH example layer

This directory contains protocol-specific layouts, bounded per-stream message
reassembly, packet-to-message adaptation, and per-stream statistics. It remains
outside `include/bytespool/` so the core library does not acquire OUCH-specific
concepts.

The `MessageFramer` currently treats the 16-bit length as the bytes following
the two-byte length field. The packet and message sizes, offsets, and codes are
carried forward from the prior application model. Confirm these against the
official wire-format specification and original sample capture before using
M8's golden result as a correctness gate.

`MessageSplitter` emits complete messages including their length prefixes.
Callbacks receive non-owning spans valid only for the callback duration.
Incomplete messages are retained per stream under `SplitterLimits`.
