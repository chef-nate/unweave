# C++ and C# interoperability

The proposed first experiment is to host .NET 10 in the native process.
This lets the asset library call managed code while the standalone shader
library stays independent of .NET.

1. Use `nethost` to locate `hostfxr`. Initialize the runtime from the bridge's
   runtime configuration. Enable `GenerateRuntimeConfigurationFiles` on the
   class library when adding the host.
2. Use `load_assembly_and_get_function_pointer` to resolve a static
   `[UnmanagedCallersOnly]` method. Start with a round trip over a caller-owned
   byte buffer before introducing CUE4Parse.
3. Specify the calling convention, buffer lifetime, lengths and error reporting.
   Catch managed exceptions inside the bridge. Keep managed objects on the
   managed side and pass data directly in memory.

[Microsoft's native hosting guide](https://learn.microsoft.com/en-us/dotnet/core/tutorials/netcore-hosting)
describes the SDK headers and runtime initialization. This path requires a
compatible installed runtime. The Arch SDK here includes the hosting headers
and libraries. Loading the runtime from C++ remains untested.

If distribution requires a self-contained shared library, evaluate
[Native AOT exports](https://learn.microsoft.com/en-us/dotnet/core/deploying/native-aot/libraries).
First verify trimming and AOT compatibility with real extraction cases and
check the platform-specific native libraries in the
[CUE4Parse project](https://github.com/FabianFG/CUE4Parse/blob/master/CUE4Parse/CUE4Parse.csproj).
No deployment model has been selected.
