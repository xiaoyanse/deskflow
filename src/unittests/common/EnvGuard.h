/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "common/Settings.h"
#include <QByteArray>
#include <QFileInfo>
#include <QString>

// Restores the variable to its previous state, so later tests see the real environment.
class EnvGuard
{
public:
  // Unsets the variable for the lifetime of the guard.
  explicit EnvGuard(const char *name) : m_name(name)
  {
    m_wasSet = qEnvironmentVariableIsSet(name);
    m_oldValue = qgetenv(name);
    qunsetenv(name);
  }

  // Sets the variable for the lifetime of the guard.
  EnvGuard(const char *name, const QString &value) : m_name(name)
  {
    m_wasSet = qEnvironmentVariableIsSet(name);
    m_oldValue = qgetenv(name);
    qputenv(name, value.toUtf8());
  }
  ~EnvGuard()
  {
    if (m_wasSet)
      qputenv(m_name, m_oldValue);
    else
      qunsetenv(m_name);
  }
  EnvGuard(const EnvGuard &) = delete;
  EnvGuard &operator=(const EnvGuard &) = delete;

private:
  const char *m_name;
  bool m_wasSet = false;
  QByteArray m_oldValue;
};

// Clears the instance isolation variables for as long as it lives, so tests do not depend on
// whether they are set outside the test process.
class IsolationEnvGuard
{
public:
  IsolationEnvGuard() : m_instance("DESKFLOW_INSTANCE"), m_settingsFile("DESKFLOW_SETTINGS_FILE"),
                        m_stateFile("DESKFLOW_STATE_FILE")
  {
  }
  IsolationEnvGuard(const IsolationEnvGuard &) = delete;
  IsolationEnvGuard &operator=(const IsolationEnvGuard &) = delete;

private:
  const EnvGuard m_instance;
  const EnvGuard m_settingsFile;
  const EnvGuard m_stateFile;
};

// Creates the settings singleton on private files. A test that clears the override variables
// afterwards (IsolationEnvGuard) would otherwise open the settings of the machine user first.
// Relative paths are made absolute, because the override variables ignore relative paths.
inline void preloadPrivateSettings(const QString &settingsFile, const QString &stateFile)
{
  const auto absoluteSettingsFile = QFileInfo(settingsFile).absoluteFilePath();
  const auto absoluteStateFile = QFileInfo(stateFile).absoluteFilePath();
  const EnvGuard settingsFileEnv("DESKFLOW_SETTINGS_FILE", absoluteSettingsFile);
  const EnvGuard stateFileEnv("DESKFLOW_STATE_FILE", absoluteStateFile);
  Settings::setSettingsFile(absoluteSettingsFile);
  Settings::setStateFile(absoluteStateFile);
}
