## ByteSpool: Overview

ByteSpool is a header-only C++23 library for reading byte streams, splitting them into frames, and accessing message fields as typed values.

### How it works

A data source provides bytes. A framer identifies complete messages, and ByteSpool’s reader passes each frame to your callback. If more bytes are needed, the reader continues reading. The reader also reports errors and summarizes the run.

You can describe message fields and layouts at compile time. ByteSpool checks many invalid layouts and field definitions during compilation.

### Project structure

- `include/` contains the library.
- `examples/ouch/` demonstrates using ByteSpool with the OUCH protocol. It also handles splitting messages across input chunks.
- `tests/` contains unit, allocation, benchmark, compile-fail, and OUCH tests.

### Design goals

ByteSpool aims to reduce runtime work and support zero-copy processing where practical. It also uses functional design principles to reduce mutable state and make the code easier to reason about. Some details, including how to handle incomplete messages across chunks, are still being developed.

### Build and test

The project uses CMake and Conan. Run `./build.sh Release` or `./build.sh Debug` to configure, build, and run the tests.

## Project History

ByteSpool grew out of challenges I encountered while working with ISO 8583 binary messages at a previous company, where the messages were handled by an in-house C implementation. That implementation was difficult to change, and inspecting and debugging payment messages could be cumbersome.

To make client-side debugging easier, I built [DARIC](https://github.com/rajabix/DARIC), a simple server that returned a hardcoded ISO 8583 message to a client. DARIC helped, but it did not give me an easy way to create arbitrary messages for edge cases or special cases. I also had to rely on the binary messages I could read in the C code’s logs. I needed a tool that could flexibly pack and unpack ISO 8583 messages with custom data, so I created an ISO 8583 library in Perl.

Writing the pack-and-unpack logic in Perl made the message processing easier to inspect and experiment with. It also helped me better understand custom fields and variations in ISO 8583 messages. I later extended the [ISO8583 library](https://github.com/rajabix/ISO8583) to support the 1987, 1993, and 2003 versions of the protocol.

In a later project, I worked on decoding binary OUCH messages. Drawing on my ISO 8583 experience, I developed a C++ processor intended to handle different protocol versions by describing their formats, rather than a separate implementation for each version. The code was clearer and more general than the earlier C implementation, but it relied heavily on late binding and did not achieve the zero-copy processing I was aiming for.

Those limitations led to ByteSpool: a ground-up implementation focused on moving message-processing work to compile time, reducing runtime overhead, and enabling zero-copy processing wherever practical. Built as a C++23 header-only library, ByteSpool uses metaprogramming, concepts, and functional programming principles to create a generic, efficient, and easier-to-reason-about foundation for binary protocol processing.

The longer-term goal is a shared encoding and decoding architecture in which adding protocol support requires only declarative schemas, with typed field access, compile-time validation, and zero-copy processing where practical. Reducing mutable state through functional design is another important principle, intended to support concurrency and maintainability without treating either as guaranteed outcomes.

