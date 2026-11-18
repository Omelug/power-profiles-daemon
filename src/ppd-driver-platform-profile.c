/*
 * Copyright (c) 2020 Bastien Nocera <hadess@hadess.net>
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License version 3 as published by
 * the Free Software Foundation.
 *
 */

#define G_LOG_DOMAIN "PlatformDriver"

#include <gudev/gudev.h>
#include <gio/gio.h>

#include "ppd-driver-platform-profile.h"
#include "ppd-utils.h"

#define LAPMODE_SYSFS_NAME "dytc_lapmode"
#define PLATFORM_PROFILE_CLASS_PATH "/sys/class/platform-profile"
#define ACPI_PLATFORM_PROFILE_PATH "/sys/firmware/acpi/platform_profile"
#define ACPI_PLATFORM_PROFILE_CHOICES_PATH "/sys/firmware/acpi/platform_profile_choices"

/* One platform profile handler: a class device, or the legacy ACPI files */
typedef struct
{
  PpdDriverPlatformProfile *driver;
  char *name;
  char *profile_path;
  char *choices_path;
  char **choices;
  gboolean usable;
  gboolean has_low_power;
  PpdProfile profile;
  GFileMonitor *mon;
  gulong changed_id;
} PlatformProfileHandler;

struct _PpdDriverPlatformProfile
{
  PpdDriver  parent_instance;

  PpdProbeResult probe_result;
  GUdevDevice *device;
  int lapmode;
  PpdProfile profile;
  GPtrArray *handlers;
  GFileMonitor *lapmode_mon;
};

G_DEFINE_TYPE (PpdDriverPlatformProfile, ppd_driver_platform_profile, PPD_TYPE_DRIVER_PLATFORM)

static void
platform_profile_handler_free (PlatformProfileHandler *handler)
{
  g_clear_signal_handler (&handler->changed_id, handler->mon);
  g_clear_object (&handler->mon);
  g_clear_pointer (&handler->choices, g_strfreev);
  g_free (handler->choices_path);
  g_free (handler->profile_path);
  g_free (handler->name);
  g_free (handler);
}

static GObject*
ppd_driver_platform_profile_constructor (GType                  type,
                                         guint                  n_construct_params,
                                         GObjectConstructParam *construct_params)
{
  GObject *object;

  object = G_OBJECT_CLASS (ppd_driver_platform_profile_parent_class)->constructor (type,
                                                                                   n_construct_params,
                                                                                   construct_params);
  g_object_set (object,
                "driver-name", "platform_profile",
                "profiles", PPD_PROFILE_PERFORMANCE | PPD_PROFILE_BALANCED | PPD_PROFILE_POWER_SAVER,
                NULL);

  return object;
}

static const char *
profile_to_platform_profile_value (PlatformProfileHandler *handler,
                                   PpdProfile              profile)
{
  switch (profile) {
  case PPD_PROFILE_POWER_SAVER:
    if (!handler->has_low_power)
      return "balanced";
    if (g_strv_contains ((const char * const*) handler->choices, "low-power"))
      return "low-power";
    if (g_strv_contains ((const char * const*) handler->choices, "cool"))
      return "cool";
    return "quiet";
  case PPD_PROFILE_BALANCED:
    return "balanced";
  case PPD_PROFILE_PERFORMANCE:
    return "performance";
  }

  g_debug ("Unhandled platform profile '%d'", profile);
  g_return_val_if_reached (NULL);
}

/* The values and their spelling are defined by the kernel ABI:
 * https://www.kernel.org/doc/Documentation/ABI/testing/sysfs-class-platform-profile
 */
static PpdProfile
platform_profile_value_to_profile (const char *str)
{
  if (str == NULL)
    return PPD_PROFILE_UNSET;

  if (g_str_equal (str, "custom"))
    return PPD_PROFILE_UNSET;

  if (g_str_equal (str, "low-power") ||
      g_str_equal (str, "quiet") ||
      g_str_equal (str, "cool"))
    return PPD_PROFILE_POWER_SAVER;

  if (g_str_equal (str, "balanced") ||
      g_str_equal (str, "balanced-performance"))
    return PPD_PROFILE_BALANCED;

  if (g_str_equal (str, "performance"))
    return PPD_PROFILE_PERFORMANCE;

  g_debug ("Unhandled platform profile '%s'", str);
  return PPD_PROFILE_UNSET;
}

static PpdProfile
read_platform_profile (PlatformProfileHandler *handler)
{
  g_autofree char *new_profile_str = NULL;
  g_autoptr(GError) error = NULL;
  PpdProfile new_profile;

  if (!g_file_get_contents (handler->profile_path,
                            &new_profile_str, NULL, &error)) {
    g_debug ("Failed to get contents for '%s': %s",
             handler->profile_path,
             error->message);
    return PPD_PROFILE_UNSET;
  }

  new_profile = platform_profile_value_to_profile (g_strchomp (new_profile_str));
  g_debug ("%s platform profile is now '%s', so profile is detected as %s",
           handler->name,
           new_profile_str,
           ppd_profile_to_str (new_profile));
  return new_profile;
}

static gboolean
save_platform_profile_choices (PlatformProfileHandler *handler)
{
  g_autofree char *choices_str = NULL;
  g_autoptr(GError) error = NULL;

  if (!g_file_get_contents (handler->choices_path,
                            &choices_str, NULL, &error)) {
    g_debug ("Failed to get contents for '%s': %s",
             handler->choices_path,
             error->message);
    return FALSE;
  }

  handler->choices = g_strsplit_set (choices_str, " \n", -1);
  return TRUE;
}

static gboolean
verify_platform_profile_choices (PlatformProfileHandler *handler)
{
  const char * const *choices = (const char * const*) handler->choices;

  if (!g_strv_contains (choices, "balanced") ||
      !g_strv_contains (choices, "performance"))
    return FALSE;

  if (g_strv_contains (choices, "low-power") ||
      g_strv_contains (choices, "quiet") ||
      g_strv_contains (choices, "cool"))
    handler->has_low_power = TRUE;
  else
    g_debug ("No \"low-power\" profile for %s, will be emulated", handler->name);
  return TRUE;
}

static void
add_handler (PpdDriverPlatformProfile *self,
             const char               *name,
             char                     *profile_path,
             char                     *choices_path)
{
  PlatformProfileHandler *handler;

  handler = g_new0 (PlatformProfileHandler, 1);
  handler->driver = self;
  handler->name = g_strdup (name);
  handler->profile_path = profile_path;
  handler->choices_path = choices_path;
  handler->profile = PPD_PROFILE_UNSET;
  g_ptr_array_add (self->handlers, handler);
}

static gint
compare_names (gconstpointer a,
               gconstpointer b)
{
  return g_strcmp0 (*(const char * const *) a, *(const char * const *) b);
}

/* Every platform profile class device. The kernel aggregates them in the
 * legacy ACPI files, which are only used without class devices (older
 * kernels): the files do not exist on a system without ACPI, and they can
 * only offer the choices that every handler has.
 * https://www.kernel.org/doc/Documentation/ABI/testing/sysfs-class-platform-profile
 */
static void
find_platform_profile_handlers (PpdDriverPlatformProfile *self)
{
  g_autofree char *class_path = NULL;
  g_autofree char *acpi_path = NULL;
  g_autoptr(GPtrArray) names = NULL;
  g_autoptr(GDir) dir = NULL;
  const char *name;

  class_path = ppd_utils_get_sysfs_path (PLATFORM_PROFILE_CLASS_PATH);
  dir = g_dir_open (class_path, 0, NULL);
  if (dir) {
    names = g_ptr_array_new_with_free_func (g_free);
    while ((name = g_dir_read_name (dir)) != NULL)
      g_ptr_array_add (names, g_strdup (name));
    g_ptr_array_sort (names, compare_names);

    for (guint i = 0; i < names->len; i++) {
      g_autofree char *profile = NULL;
      g_autofree char *choices = NULL;

      name = g_ptr_array_index (names, i);
      profile = g_build_filename (class_path, name, "profile", NULL);
      choices = g_build_filename (class_path, name, "choices", NULL);
      if (!g_file_test (profile, G_FILE_TEST_EXISTS) ||
          !g_file_test (choices, G_FILE_TEST_EXISTS))
        continue;

      add_handler (self, name, g_steal_pointer (&profile), g_steal_pointer (&choices));
    }
  }

  if (self->handlers->len > 0)
    return;

  acpi_path = ppd_utils_get_sysfs_path (ACPI_PLATFORM_PROFILE_PATH);
  if (g_file_test (acpi_path, G_FILE_TEST_EXISTS))
    add_handler (self, "ACPI", g_steal_pointer (&acpi_path),
                 ppd_utils_get_sysfs_path (ACPI_PLATFORM_PROFILE_CHOICES_PATH));
}

static gboolean
write_platform_profile (PlatformProfileHandler  *handler,
                        PpdProfile               profile,
                        GError                 **error)
{
  const char *value;
  PpdProfile new_profile;
  gboolean ret;

  value = profile_to_platform_profile_value (handler, profile);
  new_profile = platform_profile_value_to_profile (value);
  if (handler->profile == new_profile) {
    g_debug ("Not switching %s to platform profile %s for %s, already there",
             handler->name, value, ppd_profile_to_str (profile));
    return TRUE;
  }

  g_signal_handler_block (G_OBJECT (handler->mon), handler->changed_id);
  ret = ppd_utils_write (handler->profile_path, value, error);
  g_signal_handler_unblock (G_OBJECT (handler->mon), handler->changed_id);
  if (!ret)
    return FALSE;

  g_debug ("Switched %s to platform profile %s", handler->name, value);
  handler->profile = new_profile;
  return TRUE;
}

static void
update_dytc_lapmode_state (PpdDriverPlatformProfile *self)
{
  int new_lapmode;

  new_lapmode = g_udev_device_get_sysfs_attr_as_int_uncached (self->device, LAPMODE_SYSFS_NAME);
  if (new_lapmode == self->lapmode)
    return;

  self->lapmode = new_lapmode;
  g_debug ("dytc_lapmode is now %s, so profile is %s",
           self->lapmode ? "on" : "off",
           self->lapmode ? "degraded" : "not degraded");
  g_object_set (G_OBJECT (self),
                "performance-degraded", self->lapmode ? "lap-detected" : NULL,
                NULL);
}

/* A change made outside the daemon (firmware, a hotkey) on one handler
 * becomes the profile, and the other handlers follow it.
 */
static void
update_platform_profile_state (PlatformProfileHandler *changed)
{
  PpdDriverPlatformProfile *self = changed->driver;
  PpdProfile new_profile;

  new_profile = read_platform_profile (changed);
  if (new_profile == PPD_PROFILE_UNSET ||
      new_profile == changed->profile)
    return;
  changed->profile = new_profile;

  for (guint i = 0; i < self->handlers->len; i++) {
    PlatformProfileHandler *handler = g_ptr_array_index (self->handlers, i);
    g_autoptr(GError) error = NULL;

    if (handler == changed)
      continue;
    if (!write_platform_profile (handler, new_profile, &error))
      g_warning ("Failed to switch %s to %s after a change on %s: %s",
                 handler->name, ppd_profile_to_str (new_profile),
                 changed->name, error->message);
  }

  if (new_profile == self->profile)
    return;
  self->profile = new_profile;
  ppd_driver_emit_profile_changed (PPD_DRIVER (self), new_profile);
}

static void
lapmode_changed (GFileMonitor      *monitor,
                 GFile             *file,
                 GFile             *other_file,
                 GFileMonitorEvent  event_type,
                 gpointer           user_data)
{
  PpdDriverPlatformProfile *self = user_data;

  g_debug (LAPMODE_SYSFS_NAME " attribute changed (event: %d)", event_type);
  g_return_if_fail (event_type != G_FILE_MONITOR_EVENT_DELETED);

  if (event_type == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT)
    update_dytc_lapmode_state (self);
}

static void
platform_profile_changed (GFileMonitor      *monitor,
                          GFile             *file,
                          GFile             *other_file,
                          GFileMonitorEvent  event_type,
                          gpointer           user_data)
{
  PlatformProfileHandler *handler = user_data;
  PpdDriverPlatformProfile *self = handler->driver;

  g_debug ("%s platform profile changed (%d)", handler->name, event_type);
  if (self->probe_result == PPD_PROBE_RESULT_DEFER) {
    g_signal_emit_by_name (G_OBJECT (self), "probe-request", 0);
    return;
  }

  g_return_if_fail (event_type != G_FILE_MONITOR_EVENT_DELETED);

  /* sysfs_notify() reports a modification without a close-write event. */
  if (event_type == G_FILE_MONITOR_EVENT_CHANGED ||
      event_type == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT)
    update_platform_profile_state (handler);
}

static gboolean
ppd_driver_platform_profile_activate_profile (PpdDriver                   *driver,
                                              PpdProfile                   profile,
                                              PpdProfileActivationReason   reason,
                                              GError                     **error)
{
  PpdDriverPlatformProfile *self = PPD_DRIVER_PLATFORM_PROFILE (driver);
  g_autoptr(GError) first_error = NULL;
  const char *failed = NULL;

  g_return_val_if_fail (self->handlers->len > 0, FALSE);

  for (guint i = 0; i < self->handlers->len; i++) {
    PlatformProfileHandler *handler = g_ptr_array_index (self->handlers, i);
    g_autoptr(GError) local_error = NULL;

    if (write_platform_profile (handler, profile, &local_error))
      continue;

    g_debug ("Failed to write the %s platform profile: %s",
             handler->name, local_error->message);
    if (!first_error) {
      first_error = g_steal_pointer (&local_error);
      failed = handler->name;
    }
  }

  if (first_error) {
    /* Put back the handlers that did switch, as the other drivers do. */
    if (self->profile != PPD_PROFILE_UNSET) {
      for (guint i = 0; i < self->handlers->len; i++) {
        PlatformProfileHandler *handler = g_ptr_array_index (self->handlers, i);
        g_autoptr(GError) local_error = NULL;

        if (!write_platform_profile (handler, self->profile, &local_error))
          g_warning ("Failed to restore the %s platform profile: %s",
                     handler->name, local_error->message);
      }
    }
    g_propagate_prefixed_error (error, g_steal_pointer (&first_error),
                                "Failed to write the %s platform profile: ", failed);
    return FALSE;
  }

  g_debug ("Successfully switched to profile %s", ppd_profile_to_str (profile));
  self->profile = profile;
  return TRUE;
}

static int
find_dytc (GUdevDevice *dev,
           gpointer     user_data)
{
  if (g_strcmp0 (g_udev_device_get_name (dev), "thinkpad_acpi") != 0)
    return 1;

  if (!g_udev_device_get_sysfs_attr (dev, LAPMODE_SYSFS_NAME))
    return 1;

  return 0;
}

static gboolean
monitor_handler (PlatformProfileHandler *handler)
{
  g_autoptr(GFile) file = NULL;
  g_autoptr(GError) error = NULL;

  file = g_file_new_for_path (handler->profile_path);
  handler->mon = g_file_monitor (file, G_FILE_MONITOR_WATCH_HARD_LINKS, NULL, &error);
  if (!handler->mon) {
    g_debug ("Failed to monitor %s: %s", handler->profile_path, error->message);
    return FALSE;
  }
  g_file_monitor_set_rate_limit (handler->mon, 0);
  handler->changed_id = g_signal_connect (G_OBJECT (handler->mon), "changed",
                                          G_CALLBACK (platform_profile_changed), handler);
  return TRUE;
}

static PpdProbeResult
ppd_driver_platform_profile_probe (PpdDriver  *driver)
{
  PpdDriverPlatformProfile *self = PPD_DRIVER_PLATFORM_PROFILE (driver);
  guint i;

  g_return_val_if_fail (self->probe_result == PPD_PROBE_RESULT_UNSET, PPD_PROBE_RESULT_FAIL);

  /* Profile interface */
  find_platform_profile_handlers (self);
  for (i = 0; i < self->handlers->len; ) {
    PlatformProfileHandler *handler = g_ptr_array_index (self->handlers, i);

    if (save_platform_profile_choices (handler))
      i++;
    else
      g_ptr_array_remove_index (self->handlers, i);
  }
  if (self->handlers->len == 0) {
    g_debug ("No platform_profile sysfs file");
    return PPD_PROBE_RESULT_FAIL;
  }

  /* Handlers without balanced and performance are left alone. With none
   * left, wait for the choices of any of them to change. */
  self->probe_result = PPD_PROBE_RESULT_DEFER;
  for (i = 0; i < self->handlers->len; i++) {
    PlatformProfileHandler *handler = g_ptr_array_index (self->handlers, i);

    handler->usable = verify_platform_profile_choices (handler);
    if (handler->usable)
      self->probe_result = PPD_PROBE_RESULT_SUCCESS;
  }
  if (self->probe_result == PPD_PROBE_RESULT_SUCCESS) {
    for (i = 0; i < self->handlers->len; ) {
      PlatformProfileHandler *handler = g_ptr_array_index (self->handlers, i);

      if (handler->usable) {
        i++;
        continue;
      }
      g_debug ("No supported choices for the %s platform profile, ignoring it",
               handler->name);
      g_ptr_array_remove_index (self->handlers, i);
    }
  }

  for (i = 0; i < self->handlers->len; i++) {
    if (!monitor_handler (g_ptr_array_index (self->handlers, i)))
      return PPD_PROBE_RESULT_FAIL;
  }
  if (self->probe_result == PPD_PROBE_RESULT_DEFER) {
    g_debug ("No supported platform_profile choices, monitoring the sysfs files");
    return self->probe_result;
  }

  /* Lenovo-specific proximity sensor */
  self->device = ppd_utils_find_device ("platform",
                                        (GCompareFunc) find_dytc,
                                        NULL);
  if (!self->device)
    goto out;

  self->lapmode_mon = ppd_utils_monitor_sysfs_attr (self->device,
                                                    LAPMODE_SYSFS_NAME,
                                                    NULL);
  g_signal_connect_object (G_OBJECT (self->lapmode_mon), "changed",
                           G_CALLBACK (lapmode_changed), self, 0);
  update_dytc_lapmode_state (self);

out:
  /* The first handler with a known profile gives the current one; the
   * others follow it on the next profile change. */
  for (i = 0; i < self->handlers->len; i++) {
    PlatformProfileHandler *handler = g_ptr_array_index (self->handlers, i);

    handler->profile = read_platform_profile (handler);
    if (self->profile == PPD_PROFILE_UNSET && handler->profile != PPD_PROFILE_UNSET)
      self->profile = handler->profile;
  }
  if (self->profile != PPD_PROFILE_UNSET)
    ppd_driver_emit_profile_changed (PPD_DRIVER (self), self->profile);

  g_debug ("%s a dytc_lapmode sysfs attribute to thinkpad_acpi",
           self->device ? "Found" : "Didn't find");
  return PPD_PROBE_RESULT_SUCCESS;
}

static void
ppd_driver_platform_profile_finalize (GObject *object)
{
  PpdDriverPlatformProfile *driver;

  driver = PPD_DRIVER_PLATFORM_PROFILE (object);
  g_clear_pointer (&driver->handlers, g_ptr_array_unref);
  g_clear_object (&driver->device);
  g_clear_object (&driver->lapmode_mon);
  G_OBJECT_CLASS (ppd_driver_platform_profile_parent_class)->finalize (object);
}

static void
ppd_driver_platform_profile_class_init (PpdDriverPlatformProfileClass *klass)
{
  GObjectClass *object_class;
  PpdDriverClass *driver_class;

  object_class = G_OBJECT_CLASS (klass);
  object_class->constructor = ppd_driver_platform_profile_constructor;
  object_class->finalize = ppd_driver_platform_profile_finalize;

  driver_class = PPD_DRIVER_CLASS (klass);
  driver_class->probe = ppd_driver_platform_profile_probe;
  driver_class->activate_profile = ppd_driver_platform_profile_activate_profile;
}

static void
ppd_driver_platform_profile_init (PpdDriverPlatformProfile *self)
{
  self->probe_result = PPD_PROBE_RESULT_UNSET;
  self->profile = PPD_PROFILE_UNSET;
  self->handlers = g_ptr_array_new_with_free_func ((GDestroyNotify) platform_profile_handler_free);
}
