/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A display can go away while the script splash shows the boot messages, as
 * when a boot framebuffer is replaced by the real display driver. Nothing may
 * use the removed display afterwards. The displays are stand-ins, so that no
 * renderer is needed; the script plugin and the console viewer are real.
 */
#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include "ply-buffer.h"
#include "ply-event-loop.h"
#include "ply-list.h"
#include "ply-pixel-display.h"
#include "script.h"
#include "script-lib-sprite.h"

#define CHECK(condition) do { \
        if (!(condition)) { \
                fprintf (stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
                exit (EXIT_FAILURE); \
        } \
} while (0)

struct _ply_pixel_display
{
        ply_pixel_display_draw_handler_t draw_handler;
        bool                             removed;
        int                              updates;
};

static int uses_after_removal;
static bool exit_after_update;

static void
use_display (ply_pixel_display_t *display)
{
        if (display->removed)
                uses_after_removal++;
}

unsigned long
ply_pixel_display_get_width (ply_pixel_display_t *display)
{
        use_display (display);
        return 640;
}

unsigned long
ply_pixel_display_get_height (ply_pixel_display_t *display)
{
        use_display (display);
        return 480;
}

ply_renderer_t *
ply_pixel_display_get_renderer (ply_pixel_display_t *display)
{
        use_display (display);
        return NULL;
}

void
ply_pixel_display_set_draw_handler (ply_pixel_display_t             *display,
                                    ply_pixel_display_draw_handler_t draw_handler,
                                    void                            *user_data)
{
        use_display (display);
        display->draw_handler = draw_handler;
}

void
ply_pixel_display_draw_area (ply_pixel_display_t *display,
                             int                  x,
                             int                  y,
                             int                  width,
                             int                  height)
{
        use_display (display);
}

void
ply_pixel_display_pause_updates (ply_pixel_display_t *display)
{
        use_display (display);
        display->updates++;
        if (exit_after_update)
                ply_event_loop_exit (ply_event_loop_get_default (), 0);
}

void
ply_pixel_display_unpause_updates (ply_pixel_display_t *display)
{
        use_display (display);
}

int
main (void)
{
        ply_event_loop_t *loop = ply_event_loop_get_default ();
        ply_pixel_display_t boot = { 0 }, driver = { 0 };
        ply_list_t *displays = ply_list_new ();
        ply_buffer_t *boot_buffer = ply_buffer_new ();
        script_state_t *state = script_state_new (NULL);
        script_lib_sprite_data_t *data;
        int updates;

        ply_list_append_data (displays, &boot);
        data = script_lib_sprite_setup (state, displays, boot_buffer, "monospace 10", 0xffffff, 0);
        script_lib_sprite_console_viewer_show (data);
        CHECK (boot.updates > 0);

        /* Queue an update of the messages, then take the display away. */
        script_lib_sprite_console_viewer_print (data, "a boot message\n");
        script_lib_sprite_pixel_display_removed (data, &boot);
        boot.removed = true;

        /* The next display must still show the messages. */
        script_lib_sprite_pixel_display_added (data, &driver);
        script_lib_sprite_console_viewer_show (data);
        updates = driver.updates;
        script_lib_sprite_console_viewer_print (data, "another boot message\n");

        /* The removed display's update was queued first, so it is due by the
         * time this one runs.
         */
        exit_after_update = true;
        ply_event_loop_run (loop);
        CHECK (uses_after_removal == 0);
        CHECK (boot.draw_handler == NULL);
        CHECK (driver.updates > updates);

        exit_after_update = false;
        script_lib_sprite_destroy (data);
        CHECK (driver.draw_handler == NULL);
        script_state_destroy (state);
        ply_buffer_free (boot_buffer);
        ply_list_free (displays);
        puts ("script display removal with queued boot messages passed");
        return EXIT_SUCCESS;
}
