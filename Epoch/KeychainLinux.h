/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QByteArray>
#include <QDBusArgument>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QMetaType>
#include <QObject>
#include <QString>

namespace Epoch::Keychain {

struct SecretServiceSecret {
    QDBusObjectPath session;
    QByteArray parameters;
    QByteArray value;
    QString content_type;
};

QDBusArgument& operator<<(QDBusArgument&, SecretServiceSecret const&);
QDBusArgument const& operator>>(QDBusArgument const&, SecretServiceSecret&);

class PromptReceiver : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

public slots:
    void on_prompt_completed(bool dismissed, QDBusVariant const& result)
    {
        handle_prompt_completed(dismissed, result);
    }

protected:
    virtual void handle_prompt_completed(bool dismissed, QDBusVariant const& result) = 0;
};

}

Q_DECLARE_METATYPE(Epoch::Keychain::SecretServiceSecret)
