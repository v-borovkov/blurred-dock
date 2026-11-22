#include "dock.h"

static int on_command_line(GApplication *app, GApplicationCommandLine *cmdline, gpointer user_data)
{
    (void)user_data;
    int argc = 0;
    char **argv = g_application_command_line_get_arguments(cmdline, &argc);

    gboolean toggle = FALSE;
    for (int i = 1; i < argc; i++)
    {
        if (g_strcmp0(argv[i], "--toggle-launcher") == 0)
        {
            toggle = TRUE;
            break;
        }
    }
    g_strfreev(argv);

    DockState *state = (DockState *)g_object_get_data(G_OBJECT(app), "dock-state");
    if (!state)
    {
        g_application_activate(app);
        state = (DockState *)g_object_get_data(G_OBJECT(app), "dock-state");
    }

    if (toggle && state)
    {
        toggle_launcher_overlay(state);
    }

    return 0;
}

int main(int argc, char **argv)
{
    g_setenv("GSK_RENDERER", "gl", FALSE);
    g_setenv("GTK_A11Y", "none", FALSE);

    GtkApplication *app = gtk_application_new("com.github.blurreddock",
                                              G_APPLICATION_HANDLES_COMMAND_LINE);
    g_signal_connect(app, "activate", G_CALLBACK(activate_dock), NULL);
    g_signal_connect(app, "command-line", G_CALLBACK(on_command_line), NULL);

    int status = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return status;
}