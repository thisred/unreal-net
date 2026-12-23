#import "Controls.h"
#import "OrbitView.h"
#include "OrbitAppleRuntime.h"
#include "OrbitTable.inc"
#include <iterator>
#include <unistd.h>

namespace
{
using Dispatch = int32_t (*)(int32_t, uint32_t, int32_t, uint64_t, const uintptr_t*, int32_t, unichar*, int32_t);
Dispatch Entry;
OrbitView* Panel;
uint32_t Mount;
NSString* Evidence;
#if TARGET_OS_SIMULATOR
NSUInteger Step;
#endif

void Fail(NSString* text)
{
    fprintf(stderr, "Orbit error: %s\n", text.UTF8String);
    UILabel* label = (UILabel*)[Panel control:@"Status"];
    label.text = text;
    label.numberOfLines = 0;
    if (Evidence)
        [text writeToFile:[Evidence stringByAppendingPathComponent:@"error.txt"]
               atomically:YES
                 encoding:NSUTF8StringEncoding
                    error:nil];
}

bool Invoke(int32_t op, int32_t slot)
{
    unichar error[1024]{};
    int32_t code = Entry(op, Mount, slot, OrbitSchema, Functions, std::size(Functions), error, std::size(error));
    if (code == 0)
        return true;
    size_t length = 0;
    while (length < std::size(error) && error[length])
        ++length;
    Fail([NSString
        stringWithFormat:@"Dispatch %d (%d) %@", op, code, [NSString stringWithCharacters:error length:length]]);
    return false;
}

void Click(NSString* name)
{
    for (NSUInteger slot = 0; slot < std::size(WidgetNames); slot++)
    {
        if ([WidgetNames[slot] isEqualToString:name])
        {
            Invoke(OrbitClick, (int32_t)slot);
            return;
        }
    }
    Fail(@"Unregistered control");
}

#if TARGET_OS_SIMULATOR
void Capture(NSString* action)
{
    NSMutableDictionary* values =
        [@{@"pid" : @(getpid()),
           @"action" : action,
           @"schema" : [NSString stringWithFormat:@"%016llX", OrbitSchema]} mutableCopy];
    for (NSString* name : WidgetNames)
    {
        UIView* view = [Panel control:name];
        if ([view isKindOfClass:UILabel.class])
            values[name] = ((UILabel*)view).text ?: @"";
        else if ([view isKindOfClass:UIProgressView.class])
            values[name] = @(((UIProgressView*)view).progress);
        else if ([view isKindOfClass:UIButton.class])
            values[name] = @(((UIButton*)view).enabled);
    }
    NSData* data = [NSJSONSerialization dataWithJSONObject:values options:NSJSONWritingSortedKeys error:nil];
    [data writeToFile:[Evidence stringByAppendingFormat:@"/%lu.json", (unsigned long)Step++] atomically:YES];
}

void Poll()
{
    NSString* path = [Evidence stringByAppendingFormat:@"/%lu.go", (unsigned long)Step];
    NSString* name = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
    if (!name)
        return;
    UIButton* button = (UIButton*)[Panel control:name];
    if (![button isKindOfClass:UIButton.class] || !button.enabled)
    {
        Fail(@"Invalid button");
        return;
    }
    [button sendActionsForControlEvents:UIControlEventTouchUpInside];
    Capture(name);
}
#endif
} // namespace

UIView* OrbitResolve(uint64_t key)
{
    uint32_t slot = (uint32_t)key;
    if ((key >> 32) != Mount || slot >= std::size(WidgetNames) || !NSThread.isMainThread)
        return nil;
    return [Panel control:WidgetNames[slot]];
}

@interface OrbitScene : UIResponder <UIWindowSceneDelegate>
@property(nonatomic, strong) UIWindow* window;
@property(nonatomic, strong) NSTimer* timer;
@end

@implementation OrbitScene
- (void)scene:(UIScene*)scene willConnectToSession:(UISceneSession*)session options:(UISceneConnectionOptions*)options
{
    Panel = [OrbitView new];
    [Panel loadViewIfNeeded];
    self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene*)scene];
    self.window.rootViewController = Panel;
    [self.window makeKeyAndVisible];
    ++Mount;
#if TARGET_OS_SIMULATOR
    NSString* run = NSProcessInfo.processInfo.environment[@"ORBIT_AUTOTEST"];
    if (run && [[NSUUID alloc] initWithUUIDString:run])
    {
        NSString* documents =
            NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
        Evidence = [documents stringByAppendingPathComponent:run];
        [NSFileManager.defaultManager createDirectoryAtPath:Evidence
                                withIntermediateDirectories:YES
                                                 attributes:nil
                                                      error:nil];
        setenv("ORBIT_PROBE", Evidence.fileSystemRepresentation, 1);
        setenv("ORBIT_IOS_PROBE", "1", 1);
        Step = 0;
    }
#endif
    for (NSString* name : WidgetNames)
    {
        if (![Panel control:name])
        {
            Fail([@"Missing " stringByAppendingString:name]);
            return;
        }
    }
    void* entry = nullptr;
    char detail[1024]{};
    if (OrbitAppleStart(&entry, detail, sizeof(detail)) != 0)
    {
        Fail([NSString stringWithUTF8String:detail]);
        return;
    }
    Entry = reinterpret_cast<Dispatch>(entry);
    if (!Invoke(0, 0))
        return;
    Panel.clicked = ^(NSString* name) {
      Click(name);
    };
#if TARGET_OS_SIMULATOR
    if (Evidence)
    {
        Capture(@"Launch");
        self.timer = [NSTimer scheduledTimerWithTimeInterval:0.1
                                                     repeats:YES
                                                       block:^(NSTimer*) {
                                                         Poll();
                                                       }];
    }
#endif
}

- (void)sceneDidDisconnect:(UIScene*)scene
{
    [self.timer invalidate];
    Panel.clicked = nil;
    if (Entry)
        Invoke(1, 0);
    Entry = nullptr;
    Panel = nil;
}
@end

@interface OrbitApp : UIResponder <UIApplicationDelegate>
@end

@implementation OrbitApp
- (UISceneConfiguration*)application:(UIApplication*)app
    configurationForConnectingSceneSession:(UISceneSession*)session
                                   options:(UISceneConnectionOptions*)options
{
    UISceneConfiguration* config = [[UISceneConfiguration alloc] initWithName:@"Orbit" sessionRole:session.role];
    config.delegateClass = OrbitScene.class;
    return config;
}
@end

int main(int argc, char** argv)
{
    @autoreleasepool
    {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass(OrbitApp.class));
    }
}
