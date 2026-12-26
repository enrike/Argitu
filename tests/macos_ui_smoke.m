// SPDX-License-Identifier: GPL-3.0-only
#import <Cocoa/Cocoa.h>
#include "argitu_api.h"
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSView *parent = [[NSView alloc] initWithFrame:NSMakeRect(0,0,960,560)];
        void *ui = argitu_ui_open(parent,NULL,NULL,NULL,NULL,960,560);
        if (!ui || [[parent subviews] count] != 1) {
            fprintf(stderr,"Cocoa editor creation failed\n"); return 1;
        }
        argitu_ui_param(ui,P_TAME,65.f);
        float frame[FRAME_FLOATS(KMAX)] = {0};
        frame[F_BANDS] = 64.f;
        frame[F_LOUDNESS] = -1.f;
        frame[F_PEAK_IN] = .5f;
        frame[F_PEAK_OUT] = .4f;
        for (int k = 0; k < 64; ++k) frame[F_HEADER+k] = -45.f;
        argitu_ui_frame(ui,frame,FRAME_FLOATS(64));
        argitu_ui_resize(ui,720,420);
        NSView *child = [[parent subviews] objectAtIndex:0];
        NSSize size = [child frame].size;
        if (size.width != 720 || size.height != 420) {
            fprintf(stderr,"Cocoa editor resize failed\n"); return 1;
        }
        [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.1]];
        argitu_ui_close(ui);
        if ([[parent subviews] count] != 0) {
            fprintf(stderr,"Cocoa editor teardown failed\n"); return 1;
        }
        [parent release];
        puts("Cocoa editor create, resize, render and teardown: OK");
    }
    return 0;
}
