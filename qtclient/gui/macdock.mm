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

void macDisableAppNap()
{
    static id<NSObject> activity = nil;
    if (activity)
        return;
    // Sin NSActivityIdleSystemSleepDisabled: el Mac puede dormirse igual si el usuario no lo usa.
    activity = [[NSProcessInfo processInfo]
        beginActivityWithOptions:(NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical)
                          reason:@"QVD: reenvio del trafico de la sesion remota"];
#if !__has_feature(objc_arc)
    [activity retain];
#endif
}
