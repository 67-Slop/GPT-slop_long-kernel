#include <glib-object.h>
#include <string.h>

// Use the GTK 3 runtime shipped with QEMU without requiring GTK or VTE headers.
extern GType gtk_widget_get_type(void);
extern GType gtk_window_get_type(void);
extern gpointer gtk_widget_get_toplevel(gpointer);
extern gpointer gtk_widget_get_clipboard(gpointer, gpointer);
extern gpointer gdk_atom_intern_static_string(const char *);
extern void gtk_clipboard_request_text(gpointer, void (*)(gpointer, const gchar *, gpointer), gpointer);
extern gpointer gtk_accel_group_new(void);
extern void gtk_window_add_accel_group(gpointer, gpointer);
extern void gtk_accelerator_parse(const char *, guint *, guint *);
extern void gtk_accel_group_connect(gpointer, guint, guint, guint, GClosure *);

static void receive_text(gpointer clipboard, const gchar *text, gpointer terminal)
{
    // Guest input fields are single-line. Never synthesize Enter, Tab or Esc.
    if (text && gtk_widget_get_toplevel(terminal) != terminal) {
        gsize len = strcspn(text, "\r\n");
        if (len > 2048) {
            g_warning("Paste exceeds the 2048-byte guest input limit");
        } else if (len) {
            gchar *line = g_strndup(text, len);
            for (gsize i = 0; i < len; i++)
                if ((guchar)line[i] < 32 || line[i] == 127)
                    line[i] = ' ';
            // serial0 may still be hidden and have no realized VTE clipboard.
            g_signal_emit_by_name(terminal, "commit", line, (guint)len);
            g_free(line);
        }
    }
    g_object_unref(terminal);
}

static gboolean paste(gpointer group, gpointer window, guint key, guint mods, gpointer terminal)
{
    gpointer atom = gdk_atom_intern_static_string("CLIPBOARD");
    gtk_clipboard_request_text(gtk_widget_get_clipboard(window, atom),
                               receive_text, g_object_ref(terminal));
    return TRUE;
}

static gboolean on_attach(GSignalInvocationHint *hint, guint n, const GValue *args, gpointer data)
{
    gpointer widget = g_value_get_object(args);
    if (!g_str_equal(G_OBJECT_TYPE_NAME(widget), "VteTerminal"))
        return TRUE;
    gpointer window = gtk_widget_get_toplevel(widget);
    if (!G_TYPE_CHECK_INSTANCE_TYPE(window, gtk_window_get_type()))
        return TRUE;

    // Bind once on the shared window, before ramfb forwards the key to virtio.
    gpointer group = gtk_accel_group_new();
    const char *keys[] = {"<Control>v", "<Control><Shift>v"};
    for (guint i = 0; i < G_N_ELEMENTS(keys); i++) {
        guint key, mods;
        gtk_accelerator_parse(keys[i], &key, &mods);
        gtk_accel_group_connect(group, key, mods, 0,
                                g_cclosure_new_object(G_CALLBACK(paste), widget));
    }
    gtk_window_add_accel_group(window, group);
    g_object_unref(group);
    return FALSE;
}

void gtk_module_init(int *argc, char ***argv)
{
    gpointer klass = g_type_class_ref(gtk_widget_get_type());
    guint signal = g_signal_lookup("hierarchy-changed", gtk_widget_get_type());
    g_signal_add_emission_hook(signal, 0, on_attach, NULL, NULL);
    g_type_class_unref(klass);
}
