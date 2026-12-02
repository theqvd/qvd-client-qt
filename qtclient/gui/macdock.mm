#include "macdock.h"

#import <Cocoa/Cocoa.h>

static std::function<void()> g_reopen_callback;

@interface QvdReopenHandler : NSObject
- (void)handleReopen:(NSAppleEventDescriptor *)event withReply:(NSAppleEventDescriptor *)reply;
@end

@implementation QvdReopenHandler
- (void)handleReopen:(NSAppleEventDescriptor *)event withReply:(NSAppleEventDescriptor *)reply
{
    (void)event;
    (void)reply;
    if (g_reopen_callback)
        g_reopen_callback();

    // Lo que habria hecho AppKit: avisar al delegado (Qt) para que reabra/muestre sus ventanas.
    id<NSApplicationDelegate> delegate = [NSApp delegate];
    if ([delegate respondsToSelector:@selector(applicationShouldHandleReopen:hasVisibleWindows:)]) {
        BOOL visible = NO;
        for (NSWindow *w in [NSApp windows]) {
            if ([w isVisible]) { visible = YES; break; }
        }
        [delegate applicationShouldHandleReopen:NSApp hasVisibleWindows:visible];
    }
}
@end

void macInstallDockReopenHandler(std::function<void()> callback)
{
    static QvdReopenHandler *handler = nil;
    g_reopen_callback = std::move(callback);
    if (!handler)
        handler = [[QvdReopenHandler alloc] init];
    [[NSAppleEventManager sharedAppleEventManager] setEventHandler:handler
                                                       andSelector:@selector(handleReopen:withReply:)
                                                     forEventClass:kCoreEventClass
                                                        andEventID:kAEReopenApplication];
}
