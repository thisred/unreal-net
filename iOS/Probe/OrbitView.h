#import <UIKit/UIKit.h>

@interface OrbitView : UIViewController
@property(nonatomic, copy) void (^clicked)(NSString* name);
- (UIView*)control:(NSString*)name;
@end
