#include "portal.h"

#include "string_conv_a.h"

#import <Cocoa/Cocoa.h>

#include <fnmatch.h>
#include <stdlib.h>
#include <string.h>

// dows runs the application in its own thread, dialogs have to be created in the main one
static void run_on_main_thread(dispatch_block_t block)
{
    if ([NSThread isMainThread])
    {
        block();
    }
    else
    {
        dispatch_sync(dispatch_get_main_queue(), block);
    }
}

@interface LunaPanelFilter : NSObject <NSOpenSavePanelDelegate>
@property (strong) NSMutableArray<NSString *> *names;
@property (strong) NSMutableArray<NSArray<NSString *> *> *patterns;
@property (weak) NSSavePanel *panel;
@property NSInteger selected;
@end

@implementation LunaPanelFilter

- (instancetype)initWithParser:(MakePatternParser)parser context:(void *)ctx count:(int)count
{
    if ((self = [super init]))
    {
        self.names = [NSMutableArray array];
        self.patterns = [NSMutableArray array];
        for (int i = 0; i < count; ++i)
        {
            struct PortalFilter filter = parser(ctx, i);
            if (filter.name && filter.pattern)
            {
                NSMutableArray *list = [NSMutableArray array];
                const char *pattern;
                while ((pattern = pattern_parser_next(filter.pattern)))
                {
                    [list addObject:@(pattern) ?: @"*"];
                }
                [self.names addObject:@(filter.name) ?: @""];
                [self.patterns addObject:list];
            }
            str_free(filter.name);
            free(filter.pattern);
        }
    }
    return self;
}

- (BOOL)panel:(id)sender shouldEnableURL:(NSURL *)url
{
    NSNumber *isDirectory = nil;
    [url getResourceValue:&isDirectory forKey:NSURLIsDirectoryKey error:nil];
    if (isDirectory.boolValue || !self.patterns.count || [sender class] == [NSSavePanel class])
    {
        return YES;
    }
    for (NSString *pattern in self.patterns[self.selected])
    {
        // Windows takes *.* for all files, also for those without an extension
        if ([pattern isEqualToString:@"*.*"] ||
            !fnmatch(pattern.UTF8String, url.lastPathComponent.fileSystemRepresentation, FNM_CASEFOLD))
        {
            return YES;
        }
    }
    return NO;
}

- (void)filterChanged:(NSPopUpButton *)button
{
    self.selected = button.indexOfSelectedItem;
    [self.panel validateVisibleColumns];
}

- (void)attachTo:(NSSavePanel *)panel initialDir:(const char *)initialDir
{
    self.panel = panel;
    panel.delegate = self;
    if (initialDir && initialDir[0])
    {
        panel.directoryURL = [NSURL fileURLWithPath:@(initialDir) isDirectory:YES];
    }
    if (self.names.count > 1)
    {
        NSPopUpButton *button = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 0, 320, 32) pullsDown:NO];
        for (NSString *name in self.names)
        {
            // addItemWithTitle: drops items with the same title
            [button.menu addItemWithTitle:name action:nil keyEquivalent:@""];
        }
        button.target = self;
        button.action = @selector(filterChanged:);
        panel.accessoryView = button;
        if ([panel isKindOfClass:[NSOpenPanel class]])
        {
            ((NSOpenPanel *)panel).accessoryViewDisclosed = YES;
        }
    }
}

// "*.ext" of the selected filter
- (NSString *)defaultExtension
{
    if (!self.patterns.count)
    {
        return nil;
    }
    NSString *extension = [self.patterns[self.selected].firstObject pathExtension];
    return !extension.length || [extension containsString:@"*"] ? nil : extension;
}

@end

static char *copy_path(NSURL *url)
{
    return url ? strdup(url.fileSystemRepresentation) : NULL;
}

int portal_open_native_for(const char *something)
{
    NSURL *url;
    if (!strncmp(something, "http", 4))
    {
        url = [NSURL URLWithString:@(something)];
    }
    else
    {
        char *path = path_WinA_to_Unix(something);
        if (!path)
        {
            return -1;
        }
        url = [NSURL fileURLWithPath:@(path)];
        str_free(path);
    }
    return url && [[NSWorkspace sharedWorkspace] openURL:url] ? 0 : -1;
}

int portal_open_files_dialog(struct PortalFiles *out, void *hwndOwner, MakePatternParser parser, void *ctx, int filtersCount, const char *initialDir)
{
    run_on_main_thread(^{
        LunaPanelFilter *filter = [[LunaPanelFilter alloc] initWithParser:parser context:ctx count:filtersCount];
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        panel.allowsMultipleSelection = YES;
        [filter attachTo:panel initialDir:initialDir];
        if ([panel runModal] == NSModalResponseOK)
        {
            out->paths = calloc(panel.URLs.count, sizeof(char *));
            for (NSURL *url in panel.URLs)
            {
                out->paths[out->count++] = copy_path(url);
            }
        }
    });
    return 0;
}

int portal_open_file_dialog(char **out, void *hwndOwner, bool fileMustExist, MakePatternParser parser, void *ctx, int filtersCount, const char *initialDir)
{
    run_on_main_thread(^{
        LunaPanelFilter *filter = [[LunaPanelFilter alloc] initWithParser:parser context:ctx count:filtersCount];
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        [filter attachTo:panel initialDir:initialDir];
        if ([panel runModal] == NSModalResponseOK)
        {
            *out = copy_path(panel.URL);
        }
    });
    return 0;
}

int portal_save_file_dialog(char **out, void *hwndOwner, MakePatternParser parser, void *ctx, int filtersCount, const char *defaultName, const char *initialDir)
{
    run_on_main_thread(^{
        LunaPanelFilter *filter = [[LunaPanelFilter alloc] initWithParser:parser context:ctx count:filtersCount];
        NSSavePanel *panel = [NSSavePanel savePanel];
        if (defaultName && defaultName[0])
        {
            panel.nameFieldStringValue = @(defaultName);
        }
        [filter attachTo:panel initialDir:initialDir];
        if ([panel runModal] == NSModalResponseOK)
        {
            NSURL *url = panel.URL;
            NSString *extension = [filter defaultExtension];
            NSURL *full = extension ? [url URLByAppendingPathExtension:extension] : nil;
            // The panel has not asked to replace a file with the extension added
            if (full && !url.pathExtension.length && ![full checkResourceIsReachableAndReturnError:nil])
            {
                url = full;
            }
            *out = copy_path(url);
        }
    });
    return 0;
}

int portal_choose_directory(char **out, void *hwndOwner, const char *title, const char *initialDir)
{
    run_on_main_thread(^{
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = NO;
        panel.canChooseDirectories = YES;
        panel.canCreateDirectories = YES;
        if (title && title[0])
        {
            panel.message = @(title);
        }
        if (initialDir && initialDir[0])
        {
            panel.directoryURL = [NSURL fileURLWithPath:@(initialDir) isDirectory:YES];
        }
        if ([panel runModal] == NSModalResponseOK)
        {
            *out = copy_path(panel.URL);
        }
    });
    return 0;
}
