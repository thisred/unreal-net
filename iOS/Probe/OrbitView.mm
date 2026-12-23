#import "OrbitView.h"
#include <cmath>

static UIColor* RGB(unsigned value)
{
    return [UIColor colorWithRed:(value >> 16) / 255.0
                           green:((value >> 8) & 255) / 255.0
                            blue:(value & 255) / 255.0
                           alpha:1];
}

static CGRect Disc(CGFloat x, CGFloat y, CGFloat radius)
{
    return CGRectMake(x - radius, y - radius, 2 * radius, 2 * radius);
}

static void Beacon(CGContextRef context, CGFloat x, CGFloat y, UIColor* color)
{
    CGContextSaveGState(context);
    CGContextSetShadowWithColor(context, CGSizeZero, 9, color.CGColor);
    [color setFill];
    CGContextFillEllipseInRect(context, Disc(x, y, 3));
    [[color colorWithAlphaComponent:0.6] setStroke];
    CGContextStrokeEllipseInRect(context, Disc(x, y, 7));
    CGContextRestoreGState(context);
}

@interface OrbitRadar : UIView
@end

@implementation OrbitRadar
- (void)tintColorDidChange
{
    [super tintColorDidChange];
    [self setNeedsDisplay];
}

- (void)drawRect:(CGRect)rect
{
    CGContextRef c = UIGraphicsGetCurrentContext();
    CGFloat scale = MIN(self.bounds.size.width, self.bounds.size.height) / 320;
    CGContextTranslateCTM(c, CGRectGetMidX(self.bounds), CGRectGetMidY(self.bounds));
    CGContextScaleCTM(c, scale, scale);
    CGContextSetLineWidth(c, 0.8);
    UIColor* accent = self.tintColor;

    CGContextSaveGState(c);
    CGContextAddEllipseInRect(c, Disc(0, 0, 135));
    CGContextClip(c);
    [RGB(0x0D1D30) setFill];
    CGContextFillRect(c, Disc(0, 0, 135));
    [RGB(0x182F43) setStroke];
    for (int i = -8; i <= 8; ++i)
    {
        CGContextMoveToPoint(c, -135, i * 16);
        CGContextAddLineToPoint(c, 135, i * 16);
        CGContextMoveToPoint(c, i * 16, -135);
        CGContextAddLineToPoint(c, i * 16, 135);
    }
    CGContextStrokePath(c);
    for (int i = 0; i < 210; ++i)
    {
        CGFloat x = std::sin(i * 23.78) * 138;
        CGFloat y = std::cos(i * 59.81) * 138;
        [[UIColor.whiteColor colorWithAlphaComponent:0.25 + (i % 6) * 0.1] setFill];
        CGContextFillEllipseInRect(c, Disc(x, y, (i % 4 + 2) * 0.16));
    }
    [RGB(0x35506B) setStroke];
    for (int i = 1; i <= 4; ++i)
        CGContextStrokeEllipseInRect(c, Disc(0, 0, i * 33.75));
    CGContextRotateCTM(c, -M_PI / 6);
    [RGB(0x587C9B) setStroke];
    CGContextStrokeEllipseInRect(c, CGRectMake(-122, -50, 244, 100));
    CGContextStrokeEllipseInRect(c, CGRectMake(-83, -29, 166, 58));
    Beacon(c, -122, 0, RGB(0xFFBD72));
    Beacon(c, 66.4, -17.4, accent);
    CGContextRestoreGState(c);

    CGContextSaveGState(c);
    for (int i = 0; i < 120; ++i)
    {
        [(i % 10 ? RGB(0x47647F) : accent) setFill];
        CGContextFillRect(c, i % 10 ? CGRectMake(-0.45, 139, 0.9, 3) : CGRectMake(-1, 138, 2, 8));
        CGContextRotateCTM(c, M_PI / 60);
    }
    CGContextRestoreGState(c);
    NSDictionary* style = @{
        NSFontAttributeName : [UIFont monospacedDigitSystemFontOfSize:9 weight:UIFontWeightMedium],
        NSForegroundColorAttributeName : RGB(0x86A3BC)
    };
    [@"000" drawAtPoint:CGPointMake(-8, -159) withAttributes:style];
    [@"180" drawAtPoint:CGPointMake(-8, 147) withAttributes:style];

    CGContextRotateCTM(c, -M_PI / 10);
    for (int i = 0; i < 32; ++i)
    {
        [[accent colorWithAlphaComponent:(32 - i) / 98.0] setFill];
        CGContextMoveToPoint(c, 0, 0);
        CGContextAddArc(c, 0, 0, 135, M_PI_2 - (i + 1) * 0.021, M_PI_2 - i * 0.021, 0);
        CGContextFillPath(c);
    }
    [accent setFill];
    CGContextFillRect(c, CGRectMake(-0.8, 0, 1.6, 135));
    [accent setStroke];
    CGContextSetLineWidth(c, 1.5);
    for (int i = 0; i < 4; ++i)
    {
        CGContextAddArc(c, 0, 0, 17, 0.12, 1.45, 0);
        CGContextStrokePath(c);
        CGContextRotateCTM(c, M_PI_2);
    }
    Beacon(c, 0, 0, UIColor.whiteColor);
}
@end

@interface OrbitButton : UIButton
@property(nonatomic, weak) OrbitRadar* radar;
@end

@implementation OrbitButton
- (void)setBackgroundColor:(UIColor*)color
{
    [super setBackgroundColor:color];
    self.radar.tintColor = color;
}

- (void)setHighlighted:(BOOL)highlighted
{
    [super setHighlighted:highlighted];
    self.alpha = highlighted ? 0.68 : 1;
}
@end

@implementation OrbitView
{
    NSMutableDictionary<NSString*, UIView*>* _controls;
    OrbitRadar* _radar;
    UILabel *_brand, *_platform, *_signalTitle, *_countTitle;
    UIView *_rule, *_divider;
}

- (UIView*)control:(NSString*)name
{
    [self loadViewIfNeeded];
    return _controls[name];
}

- (void)emitClick:(UIButton*)sender
{
    if (self.clicked)
        self.clicked(sender.accessibilityIdentifier);
}

- (void)mount:(UIView*)control name:(NSString*)name in:(UIView*)parent
{
    control.accessibilityIdentifier = name;
    _controls[name] = control;
    [parent addSubview:control];
}

static UILabel* Caption(NSString* text, CGFloat size, UIFontWeight weight, unsigned color)
{
    UILabel* label = [UILabel new];
    label.text = text;
    label.font = [UIFont systemFontOfSize:size weight:weight];
    label.textColor = RGB(color);
    label.adjustsFontSizeToFitWidth = YES;
    label.minimumScaleFactor = 0.6;
    label.userInteractionEnabled = NO;
    return label;
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    self.view.backgroundColor = RGB(0x08121E);
    _controls = [NSMutableDictionary new];
    _radar = [OrbitRadar new];
    _radar.opaque = NO;
    _radar.contentMode = UIViewContentModeRedraw;
    _radar.tintColor = RGB(0x63EDDA);
    _brand = Caption(@"Orbit", 24, UIFontWeightBold, 0xEAF5FF);
    _platform = Caption(@"UIKit · CoreCLR 11", 12, UIFontWeightMedium, 0x9BB3CB);
    _signalTitle = Caption(@"SIGNAL", 12, UIFontWeightSemibold, 0x9BB3CB);
    _countTitle = Caption(@"SCANS", 12, UIFontWeightSemibold, 0x9BB3CB);
    _rule = [UIView new];
    _divider = [UIView new];
    _rule.backgroundColor = _divider.backgroundColor = RGB(0x203749);
    for (UIView* part in @[ _radar, _brand, _platform, _signalTitle, _countTitle, _rule, _divider ])
        [self.view addSubview:part];

    UILabel* module = Caption(nil, 13, UIFontWeightSemibold, 0xEAF5FF);
    module.textAlignment = NSTextAlignmentRight;
    [self mount:module name:@"ModuleLabel" in:self.view];
    [self mount:Caption(nil, 13, UIFontWeightBold, 0x63EDDA) name:@"Sector" in:self.view];
    [self mount:Caption(nil, 32, UIFontWeightBold, 0xEAF5FF) name:@"Headline" in:self.view];
    [self mount:Caption(nil, 43, UIFontWeightBold, 0xEAF5FF) name:@"PercentLabel" in:self.view];
    [self mount:Caption(nil, 43, UIFontWeightBold, 0xEAF5FF) name:@"CountLabel" in:self.view];
    [self mount:Caption(nil, 15, UIFontWeightMedium, 0xA7BFD6) name:@"Status" in:self.view];
    UIProgressView* signal = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
    signal.trackTintColor = RGB(0x233950);
    [self mount:signal name:@"Signal" in:self.view];

    for (NSString* name in @[ @"Scan", @"Reset", @"Swap" ])
    {
        BOOL primary = [name isEqualToString:@"Scan"];
        OrbitButton* button = [[OrbitButton alloc] initWithFrame:CGRectZero];
        button.layer.cornerRadius = 12;
        if (primary)
        {
            button.radar = _radar;
            button.backgroundColor = _radar.tintColor;
        }
        else
        {
            button.backgroundColor = RGB(0x112234);
            button.layer.borderWidth = 1;
            button.layer.borderColor = RGB(0x2C4A63).CGColor;
        }
        [button addTarget:self action:@selector(emitClick:) forControlEvents:UIControlEventTouchUpInside];
        [self mount:button name:name in:self.view];
        UILabel* title = Caption(nil, 17, UIFontWeightSemibold, primary ? 0x08121E : 0xEAF5FF);
        title.textAlignment = NSTextAlignmentCenter;
        [self mount:title name:[name stringByAppendingString:@"Label"] in:button];
    }
}

- (void)viewDidLayoutSubviews
{
    [super viewDidLayoutSubviews];
    CGRect safe = self.view.safeAreaLayoutGuide.layoutFrame;
    CGFloat w = MIN(460, floor(safe.size.width * 0.88));
    CGFloat x = floor(CGRectGetMidX(safe) - w / 2);
    CGFloat top = CGRectGetMinY(safe);
    CGFloat s = MIN(1.1, MAX(0.87, safe.size.height / 750));
    CGFloat y = CGRectGetMaxY(safe) - 364 * s;
    _brand.frame = CGRectMake(x, top, 68, 44);
    _platform.frame = CGRectMake(x + 70, top + 2, w - 175, 44);
    _controls[@"ModuleLabel"].frame = CGRectMake(x + w - 102, top + 2, 102, 44);
    _rule.frame = CGRectMake(x, top + 46, w, 1);
    _radar.frame = CGRectMake(x, top + 54, w, MAX(0, y - top - 63));
    _controls[@"Sector"].frame = CGRectMake(x, y, w, 20 * s);
    _controls[@"Headline"].frame = CGRectMake(x, y + 22 * s, w, 42 * s);
    CGFloat split = floor(w * 0.62);
    _signalTitle.frame = CGRectMake(x, y + 80 * s, split, 16 * s);
    _countTitle.frame = CGRectMake(x + split, y + 80 * s, w - split, 16 * s);
    _divider.frame = CGRectMake(x + split - 25, y + 82 * s, 1, 58 * s);
    _controls[@"PercentLabel"].frame = CGRectMake(x, y + 96 * s, split - 30, 50 * s);
    _controls[@"CountLabel"].frame = CGRectMake(x + split, y + 96 * s, w - split, 50 * s);
    UIView* signal = _controls[@"Signal"];
    signal.transform = CGAffineTransformIdentity;
    signal.frame = CGRectMake(x, y + 159 * s, w, 4);
    signal.transform = CGAffineTransformMakeScale(1, 2);
    _controls[@"Status"].frame = CGRectMake(x, y + 176 * s, w, 30 * s);
    CGFloat primaryWidth = floor(w * 0.66);
    _controls[@"Scan"].frame = CGRectMake(x, y + 225 * s, primaryWidth, 58 * s);
    _controls[@"Reset"].frame = CGRectMake(x + primaryWidth + 12, y + 225 * s, w - primaryWidth - 12, 58 * s);
    _controls[@"Swap"].frame = CGRectMake(x, y + 295 * s, w, 52 * s);
    for (NSString* name in @[ @"Scan", @"Reset", @"Swap" ])
        _controls[[name stringByAppendingString:@"Label"]].frame = CGRectInset(_controls[name].bounds, 8, 0);
}
@end
