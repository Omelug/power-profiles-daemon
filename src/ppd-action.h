/*
 * Copyright (c) 2020 Bastien Nocera <hadess@hadess.net>
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License version 3 as published by
 * the Free Software Foundation.
 *
 */

#pragma once

#include <glib-object.h>
#include "ppd-profile.h"

#define PPD_TYPE_ACTION (ppd_action_get_type ())
G_DECLARE_DERIVABLE_TYPE (PpdAction, ppd_action, PPD, ACTION, GObject)

/**
 * PpdActionClass:
 * @parent_class: The parent class.
 * @probe: Called by the daemon on startup.
 * @activate_profile: Called by the daemon when the profile changes.
 * @power_changed: Called by the daemon when the power source changes.
 * @battery_changed: Called by the daemon when the battery level changes.
 * @load_settings: Called by the daemon on every action, blocked or not, with
 *   the contents of power-profiles-daemon.conf and its drop-ins, before
 *   @probe if the action gets probed. An action reads the group named after
 *   it, from ppd_action_get_action_name().
 * @settings_keys: The keys @load_settings reads, so the daemon can warn about
 *   any other key in the action's group. An action that implements
 *   @load_settings must set it.
 *
 * New profile actions should derive from #PpdAction and implement
 * at least @activate_profile.
 */
struct _PpdActionClass
{
  GObjectClass   parent_class;

  PpdProbeResult (* probe)            (PpdAction                   *action);
  gboolean       (* activate_profile) (PpdAction                   *action,
                                       PpdProfile                   profile,
                                       GError                     **error);
  gboolean       (* power_changed)    (PpdAction                   *action,
                                       PpdPowerChangedReason        reason,
                                       GError                     **error);
  gboolean       (* battery_changed)  (PpdAction                   *action,
                                       gdouble                      val,
                                       GError                     **error);
  void           (* load_settings)    (PpdAction                   *action,
                                       GKeyFile                    *settings);
  const char * const *settings_keys;

};

#ifndef __GTK_DOC_IGNORE__
PpdProbeResult ppd_action_probe (PpdAction *action);
gboolean ppd_action_activate_profile (PpdAction *action, PpdProfile profile, GError **error);
gboolean ppd_action_power_changed (PpdAction *action, PpdPowerChangedReason reason, GError **error);
gboolean ppd_action_battery_changed (PpdAction *action, gdouble val, GError **error);
void ppd_action_load_settings (PpdAction *action, GKeyFile *settings);
const char *ppd_action_get_action_name (PpdAction *action);
const char *ppd_action_get_action_description (PpdAction *action);
void ppd_action_set_active (PpdAction *action,
                            gboolean   active);
gboolean ppd_action_get_active (PpdAction *action);
gboolean ppd_action_get_optin (PpdAction *action);
#endif
