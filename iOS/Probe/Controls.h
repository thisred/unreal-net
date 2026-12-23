#import <UIKit/UIKit.h>
#include <stdint.h>

UIView* OrbitResolve(uint64_t key);

int32_t UWidget_GetIsEnabled(uint64_t key, uint8_t* out);
int32_t UWidget_SetIsEnabled(uint64_t key, uint8_t value);
int32_t UWidget_GetRenderOpacity(uint64_t key, float* out);
int32_t UWidget_SetRenderOpacity(uint64_t key, float value);
int32_t UButton_SetBackgroundColor(uint64_t key, uint32_t rgb);
int32_t UButton_SetColorAndOpacity(uint64_t key, uint32_t rgb);
int32_t UTextBlock_GetText(uint64_t key, unichar* out, int32_t capacity);
int32_t UTextBlock_SetText(uint64_t key, const unichar* text, int32_t length);
int32_t UTextBlock_SetColorAndOpacity(uint64_t key, uint32_t rgb);
int32_t UTextBlock_SetAutoWrapText(uint64_t key, uint8_t value);
int32_t UProgressBar_GetPercent(uint64_t key, float* out);
int32_t UProgressBar_SetPercent(uint64_t key, float value);
int32_t UProgressBar_SetFillColorAndOpacity(uint64_t key, uint32_t rgb);
