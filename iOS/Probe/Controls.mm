#import "Controls.h"

static id ResolveAs(uint64_t key, Class type)
{
    UIView* target = OrbitResolve(key);
    return [target isKindOfClass:type] ? target : nil;
}

static UIColor* FromRgb(uint32_t rgb)
{
    return [UIColor colorWithRed:((rgb >> 16) & 255) / 255.0
                           green:((rgb >> 8) & 255) / 255.0
                            blue:(rgb & 255) / 255.0
                           alpha:1];
}

int32_t UWidget_GetIsEnabled(uint64_t key, uint8_t* out)
{
    UIView* view = OrbitResolve(key);
    if (!view || !out)
        return -1;
    if ([view isKindOfClass:UIControl.class])
        *out = [(UIControl*)view isEnabled];
    else if ([view isKindOfClass:UILabel.class])
        *out = [(UILabel*)view isEnabled];
    else
        *out = (view.accessibilityTraits & UIAccessibilityTraitNotEnabled) == 0;
    return 0;
}

int32_t UWidget_SetIsEnabled(uint64_t key, uint8_t value)
{
    UIView* view = OrbitResolve(key);
    if (!view)
        return -1;
    if ([view isKindOfClass:UIControl.class])
        [(UIControl*)view setEnabled:value != 0];
    else if ([view isKindOfClass:UILabel.class])
        [(UILabel*)view setEnabled:value != 0];
    else if (value)
        view.accessibilityTraits &= ~UIAccessibilityTraitNotEnabled;
    else
        view.accessibilityTraits |= UIAccessibilityTraitNotEnabled;
    return 0;
}

int32_t UWidget_GetRenderOpacity(uint64_t key, float* out)
{
    UIView* view = OrbitResolve(key);
    if (!view || !out)
        return -1;
    *out = (float)view.alpha;
    return 0;
}

int32_t UWidget_SetRenderOpacity(uint64_t key, float value)
{
    UIView* view = OrbitResolve(key);
    if (!view)
        return -1;
    view.alpha = value;
    return 0;
}

int32_t UButton_SetBackgroundColor(uint64_t key, uint32_t rgb)
{
    UIButton* button = ResolveAs(key, UIButton.class);
    if (!button)
        return -1;
    button.backgroundColor = FromRgb(rgb);
    return 0;
}

int32_t UButton_SetColorAndOpacity(uint64_t key, uint32_t rgb)
{
    UIButton* button = ResolveAs(key, UIButton.class);
    if (!button)
        return -1;
    UIColor* color = FromRgb(rgb);
    button.tintColor = color;
    for (UIView* child in button.subviews)
        if ([child isKindOfClass:UILabel.class])
            [(UILabel*)child setTextColor:color];
    return 0;
}

int32_t UTextBlock_GetText(uint64_t key, unichar* out, int32_t capacity)
{
    UILabel* label = ResolveAs(key, UILabel.class);
    if (!label || capacity < 0)
        return -1;
    NSString* text = label.text;
    NSUInteger length = text.length;
    if (length > INT32_MAX)
        return -1;
    if (length != 0 && length <= (NSUInteger)capacity)
    {
        if (!out)
            return -1;
        [text getCharacters:out range:NSMakeRange(0, length)];
    }
    return (int32_t)length;
}

int32_t UTextBlock_SetText(uint64_t key, const unichar* text, int32_t length)
{
    UILabel* label = ResolveAs(key, UILabel.class);
    if (!label || length < 0 || (!text && length))
        return -1;
    label.text = length ? [NSString stringWithCharacters:text length:(NSUInteger)length] : @"";
    if ([label.superview isKindOfClass:UIButton.class])
        label.superview.accessibilityLabel = label.text;
    return 0;
}

int32_t UTextBlock_SetColorAndOpacity(uint64_t key, uint32_t rgb)
{
    UILabel* label = ResolveAs(key, UILabel.class);
    if (!label)
        return -1;
    label.textColor = FromRgb(rgb);
    return 0;
}

int32_t UTextBlock_SetAutoWrapText(uint64_t key, uint8_t value)
{
    UILabel* label = ResolveAs(key, UILabel.class);
    if (!label)
        return -1;
    label.numberOfLines = value ? 0 : 1;
    label.lineBreakMode = value ? NSLineBreakByWordWrapping : NSLineBreakByTruncatingTail;
    label.adjustsFontSizeToFitWidth = !value;
    return 0;
}

int32_t UProgressBar_GetPercent(uint64_t key, float* out)
{
    UIProgressView* bar = ResolveAs(key, UIProgressView.class);
    if (!bar || !out)
        return -1;
    *out = bar.progress;
    return 0;
}

int32_t UProgressBar_SetPercent(uint64_t key, float value)
{
    UIProgressView* bar = ResolveAs(key, UIProgressView.class);
    if (!bar)
        return -1;
    [bar setProgress:value animated:NO];
    return 0;
}

int32_t UProgressBar_SetFillColorAndOpacity(uint64_t key, uint32_t rgb)
{
    UIProgressView* bar = ResolveAs(key, UIProgressView.class);
    if (!bar)
        return -1;
    bar.progressTintColor = FromRgb(rgb);
    return 0;
}
