#include "OrbitAppleRuntime.h"

#import <Foundation/Foundation.h>
#include <TargetConditionals.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stdio.h>
#include <string.h>

namespace
{
// .NET 11 ABI: dotnet/runtime, src/native/corehost/host_runtime_contract.h.
struct NativeCodeContext
{
    size_t size;
    const char* assemblyPath;
    const char* ownerCompositeName;
};

struct NativeCodeData
{
    size_t size;
    void* header;
    size_t imageSize;
    void* imageBase;
};

struct HostContract
{
    size_t size;
    void* context;
    size_t (*getProperty)(const char*, char*, size_t, void*);
    bool (*bundleProbe)(const char*, int64_t*, int64_t*, int64_t*);
    const void* (*pinvokeOverride)(const char*, const char*);
    bool (*assemblyProbe)(const char*, void**, int64_t*);
    bool (*getNativeCodeData)(const NativeCodeContext*, NativeCodeData*);
};

using Initialize = int (*)(const char*, const char*, int, const char**, const char**, void**, unsigned int*);
using CreateDelegate = int (*)(void*, unsigned int, const char*, const char*, const char*, void**);
using SetErrorWriter = int (*)(void (*)(const char*));

struct Framework
{
    const char* name;
    void* handle;
};

Framework SystemLibraries[] = {
    {"libSystem.Native", nullptr},
    {"libSystem.Globalization.Native", nullptr},
    {"libSystem.IO.Compression.Native", nullptr},
    {"libSystem.Net.Security.Native", nullptr},
    {"libSystem.Security.Cryptography.Native.Apple", nullptr},
};

NativeCodeData Composite{};
void* DispatchEntry = nullptr;
char StartupError[1024]{};
thread_local char RuntimeError[512]{};

void RecordError(const char* message)
{
    if (message)
    {
        snprintf(RuntimeError, sizeof(RuntimeError), "%s", message);
    }
}

void* LoadFramework(NSString* directory, const char* name)
{
    NSString* path = [directory stringByAppendingFormat:@"/%s.framework/%s", name, name];
    void* handle = dlopen(path.fileSystemRepresentation, RTLD_LOCAL | RTLD_LAZY);
    if (!handle)
    {
        snprintf(StartupError, sizeof(StartupError), "Cannot load %s: %s", name, dlerror());
    }
    return handle;
}

const void* ResolveImport(const char* library, const char* symbol)
{
    if (strcmp(library, "__Internal") == 0)
    {
        return dlsym(RTLD_DEFAULT, symbol);
    }
    for (const Framework& framework : SystemLibraries)
    {
        if (strcmp(library, framework.name) == 0)
        {
            return dlsym(framework.handle, symbol);
        }
    }
    return nullptr;
}

bool ReadComposite(void* handle)
{
    void* header = dlsym(handle, "RTR_HEADER");
    Dl_info image{};
    if (!header || !dladdr(header, &image) || !image.dli_fbase)
    {
        snprintf(StartupError, sizeof(StartupError), "Cannot locate Microsoft.NETCore.App.r2r RTR_HEADER");
        return false;
    }
    const auto* base = static_cast<const mach_header_64*>(image.dli_fbase);
    const auto* cursor = reinterpret_cast<const unsigned char*>(base + 1);
    size_t imageSize = 0;
    for (uint32_t index = 0; index < base->ncmds; ++index)
    {
        const auto* command = reinterpret_cast<const load_command*>(cursor);
        if (command->cmd == LC_SEGMENT_64)
        {
            const auto* segment = reinterpret_cast<const segment_command_64*>(cursor);
            const size_t end = segment->vmaddr + segment->vmsize;
            if (end > imageSize)
            {
                imageSize = end;
            }
        }
        cursor += command->cmdsize;
    }
    Composite = {sizeof(NativeCodeData), header, imageSize, image.dli_fbase};
    return true;
}

bool ResolveComposite(const NativeCodeContext* context, NativeCodeData* data)
{
    if (!context || !context->ownerCompositeName || !data ||
        strcmp(context->ownerCompositeName, "Microsoft.NETCore.App.r2r.dylib") != 0)
    {
        return false;
    }
    *data = Composite;
    return true;
}

NSString* FindAssemblies(NSString* directory)
{
    NSError* error = nil;
    NSArray<NSString*>* names = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:directory error:&error];
    if (!names)
    {
        snprintf(StartupError, sizeof(StartupError), "Cannot read Managed: %s", error.localizedDescription.UTF8String);
        return nil;
    }
    if (![names containsObject:@"Orbit.Host.dll"] || ![names containsObject:@"Orbit.Game.dll"])
    {
        snprintf(StartupError, sizeof(StartupError), "Managed requires Orbit.Host.dll and Orbit.Game.dll");
        return nil;
    }
    NSMutableArray<NSString*>* paths = [NSMutableArray array];
    for (NSString* name in names)
    {
        if ([name.pathExtension caseInsensitiveCompare:@"dll"] == NSOrderedSame &&
            [name caseInsensitiveCompare:@"Orbit.Game.dll"] != NSOrderedSame)
        {
            [paths addObject:[directory stringByAppendingPathComponent:name]];
        }
    }
    return [paths componentsJoinedByString:@":"];
}

void StartRuntime()
{
    NSBundle* app = NSBundle.mainBundle;
    NSString* managed = [app.bundlePath stringByAppendingPathComponent:@"Managed"];
    NSString* assemblies = FindAssemblies(managed);
    if (!assemblies)
    {
        return;
    }

    NSString* frameworks = [app.bundlePath stringByAppendingPathComponent:@"Frameworks"];
    void* runtime = LoadFramework(frameworks, "libcoreclr");
    if (!runtime)
    {
        return;
    }
    for (Framework& framework : SystemLibraries)
    {
        framework.handle = LoadFramework(frameworks, framework.name);
        if (!framework.handle)
        {
            return;
        }
    }
    void* composite = LoadFramework(frameworks, "Microsoft.NETCore.App.r2r");
    if (!composite || !ReadComposite(composite))
    {
        return;
    }
    auto initialize = reinterpret_cast<Initialize>(dlsym(runtime, "coreclr_initialize"));
    auto createDelegate = reinterpret_cast<CreateDelegate>(dlsym(runtime, "coreclr_create_delegate"));
    auto setErrorWriter = reinterpret_cast<SetErrorWriter>(dlsym(runtime, "coreclr_set_error_writer"));
    if (!initialize || !createDelegate || !setErrorWriter)
    {
        snprintf(StartupError, sizeof(StartupError), "Missing .NET 11 CoreCLR hosting exports");
        return;
    }

    // CoreCLR retains the contract and calls it after startup on arbitrary threads.
    static HostContract contract{sizeof(HostContract), nullptr, nullptr,         nullptr,
                                 ResolveImport,        nullptr, ResolveComposite};
    char address[19];
    snprintf(address, sizeof(address), "0x%zx", reinterpret_cast<size_t>(&contract));
#if TARGET_OS_SIMULATOR
    const char* rid = "iossimulator-arm64";
#else
    const char* rid = "ios-arm64";
#endif
    const char* root = managed.fileSystemRepresentation;
    const char* keys[] = {"RUNTIME_IDENTIFIER",
                          "APP_CONTEXT_BASE_DIRECTORY",
                          "APP_PATHS",
                          "TRUSTED_PLATFORM_ASSEMBLIES",
                          "NATIVE_DLL_SEARCH_DIRECTORIES",
                          "HOST_RUNTIME_CONTRACT",
                          "System.Globalization.Hybrid",
                          "System.Threading.Thread.EnableAutoreleasePool"};
    const char* values[] = {rid,     root,   root,  assemblies.UTF8String, frameworks.fileSystemRepresentation,
                            address, "true", "true"};
    static_assert(sizeof(keys) == sizeof(values));
    void* host = nullptr;
    unsigned int domain = 0;
    setErrorWriter(RecordError);
    int status = initialize(app.executablePath.fileSystemRepresentation, "Orbit.Host.dll", sizeof(keys) / sizeof(*keys),
                            keys, values, &host, &domain);
    if (status < 0 || !host)
    {
        snprintf(StartupError, sizeof(StartupError), "coreclr_initialize failed 0x%08X %s", unsigned(status),
                 RuntimeError);
    }
    else
    {
        status = createDelegate(host, domain, "Orbit.Host", "Orbit.Host.Entry", "Dispatch", &DispatchEntry);
        if (status < 0 || !DispatchEntry)
        {
            DispatchEntry = nullptr;
            snprintf(StartupError, sizeof(StartupError), "Orbit.Host.Entry.Dispatch failed 0x%08X %s", unsigned(status),
                     RuntimeError);
        }
    }
    setErrorWriter(nullptr);
}
} // namespace

extern "C" int OrbitAppleStart(void** entry, char* error, size_t capacity)
{
    if (!entry)
    {
        if (error && capacity)
        {
            snprintf(error, capacity, "Missing entry output");
        }
        return -1;
    }
    static dispatch_once_t once;
    dispatch_once(&once, ^{
      @autoreleasepool
      {
#if __has_feature(objc_exceptions)
          @try
          {
#endif
              StartRuntime();
#if __has_feature(objc_exceptions)
          }
          @catch (NSException* exception)
          {
              DispatchEntry = nullptr;
              snprintf(StartupError, sizeof(StartupError), "Startup exception: %s", exception.description.UTF8String);
          }
#endif
      }
    });
    *entry = DispatchEntry;
    if (error && capacity)
    {
        snprintf(error, capacity, "%s", StartupError);
    }
    return *entry ? 0 : -1;
}
