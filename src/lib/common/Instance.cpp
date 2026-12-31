/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "Instance.h"

#include "common/Constants.h"

#include <QFileInfo>

namespace deskflow::common {
namespace {

const auto kInstanceEnv = "DESKFLOW_INSTANCE";
constexpr int kLabelMaxLength = 32;

bool isValidLabel(const QString &label)
{
  // Checked by hand, not by a static pattern object: instanceName() also runs during static
  // initialization, where the construction order of pattern objects is not defined.
  if (label.isEmpty() || label.size() > kLabelMaxLength)
    return false;
  for (const auto ch : label) {
    const auto c = ch.unicode();
    const bool allowed =
        (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!allowed)
      return false;
  }
  return true;
}

std::optional<QString> absoluteEnvPath(const char *env)
{
  const auto path = qEnvironmentVariable(env);
  if (path.isEmpty() || !QFileInfo(path).isAbsolute())
    return std::nullopt;
  return path;
}

} // namespace

QString instanceName(const QString &name)
{
  const auto label = qEnvironmentVariable(kInstanceEnv);
  if (!isValidLabel(label))
    return name;
  return QStringLiteral("%1-%2").arg(name, label);
}

QString coreIpcName()
{
  return instanceName(kCoreIpcName);
}

QString daemonIpcName()
{
  return instanceName(kDaemonIpcName);
}

#ifdef _WIN32
std::wstring closeEventName()
{
  const auto name = instanceName(QString::fromStdWString(kCloseEventName));
  return name.toStdWString();
}
#endif

std::optional<QString> settingsFileOverride()
{
  return absoluteEnvPath("DESKFLOW_SETTINGS_FILE");
}

std::optional<QString> stateFileOverride()
{
  return absoluteEnvPath("DESKFLOW_STATE_FILE");
}

} // namespace deskflow::common
