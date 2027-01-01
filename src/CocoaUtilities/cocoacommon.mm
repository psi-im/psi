/*
 * cocoacommon.mm - common utilities for cocoa framework
 * Copyright (C) 2010  Tobias Markmann
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "cocoacommon.h"

#include <Cocoa/Cocoa.h>

int macosCommonFirstWeekday()
{
    int         firstDay;
    NSCalendar *cal = [NSCalendar currentCalendar];
    firstDay        = ([cal firstWeekday] + 5) % 7 + 1;
    return firstDay;
}

void macosSetDefaultXmppHandler()
{
    NSBundle *bundle = [NSBundle mainBundle];
    if (@available(macOS 12.0, *)) {
        [[NSWorkspace sharedWorkspace] setDefaultApplicationAtURL:[bundle bundleURL]
                                            toOpenURLsWithScheme:@"xmpp"
                                               completionHandler:^(NSError *error) {
            if (error) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    [[NSApplication sharedApplication] presentError:error];
                });
            }
        }];
    } else if ([bundle bundleIdentifier]) {
        OSStatus result = LSSetDefaultHandlerForURLScheme(CFSTR("xmpp"), (__bridge CFStringRef)[bundle bundleIdentifier]);
        if (result != noErr)
            [[NSApplication sharedApplication] presentError:[NSError errorWithDomain:NSOSStatusErrorDomain
                                                                                code:result userInfo:nil]];
    }
}
