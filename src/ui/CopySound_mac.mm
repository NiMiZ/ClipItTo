#import <AppKit/AppKit.h>

#include "CopySound.h"

namespace clipitto::ui {

void playCopySound()
{
    // Kept for the process: a sound that is freed while it plays goes silent.
    static NSSound* sound = [] {
        const QByteArray& bytes = copySoundBytes();
        if (bytes.isEmpty()) {
            return static_cast<NSSound*>(nil);
        }
        return [[NSSound alloc] initWithData:[NSData dataWithBytes:bytes.constData() length:static_cast<NSUInteger>(bytes.size())]];
    }();
    if (sound == nil) {
        return;
    }
    [sound stop]; // a play() on a sound that is still playing does nothing
    [sound play];
}

} // namespace clipitto::ui
