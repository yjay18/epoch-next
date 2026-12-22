/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/Memory.h>
#include <AK/Random.h>
#include <AK/ScopeGuard.h>
#include <Epoch/Epoch.h>
#include <Epoch/Identity.h>
#include <Epoch/Keychain.h>
#include <Epoch/KeychainLinux.h>

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QList>
#include <QMap>
#include <QMetaObject>
#include <QVariantMap>
#include <memory>
#include <mutex>

namespace Epoch::Keychain {

using StringMap = QMap<QString, QString>;

QDBusArgument& operator<<(QDBusArgument& argument, SecretServiceSecret const& secret)
{
    argument.beginStructure();
    argument << secret.session << secret.parameters << secret.value << secret.content_type;
    argument.endStructure();
    return argument;
}

QDBusArgument const& operator>>(QDBusArgument const& argument, SecretServiceSecret& secret)
{
    argument.beginStructure();
    argument >> secret.session >> secret.parameters >> secret.value >> secret.content_type;
    argument.endStructure();
    return argument;
}

}

namespace Epoch::Keychain {
namespace {

inline QString dbus_service() { return QStringLiteral("org.freedesktop.DBus"); }
inline QString dbus_path() { return QStringLiteral("/org/freedesktop/DBus"); }
inline QString dbus_interface() { return QStringLiteral("org.freedesktop.DBus"); }
inline QString dbus_props_interface() { return QStringLiteral("org.freedesktop.DBus.Properties"); }

inline QString secret_service() { return QStringLiteral("org.freedesktop.secrets"); }
inline QString secret_service_path() { return QStringLiteral("/org/freedesktop/secrets"); }
inline QString secret_service_interface() { return QStringLiteral("org.freedesktop.Secret.Service"); }
inline QString collection_interface() { return QStringLiteral("org.freedesktop.Secret.Collection"); }
inline QString item_interface() { return QStringLiteral("org.freedesktop.Secret.Item"); }
inline QString session_interface() { return QStringLiteral("org.freedesktop.Secret.Session"); }
inline QString prompt_interface() { return QStringLiteral("org.freedesktop.Secret.Prompt"); }

void ensure_meta_types()
{
    static std::once_flag once;
    std::call_once(once, [] {
        qDBusRegisterMetaType<SecretServiceSecret>();
        qDBusRegisterMetaType<StringMap>();
        qDBusRegisterMetaType<QList<QDBusObjectPath>>();
    });
}

QString qstring_from_sv(StringView view)
{
    return QString::fromUtf8(view.characters_without_null_termination(), static_cast<qsizetype>(view.length()));
}

StringMap make_attributes(QString const& service, QString const& account)
{
    return {
        { QStringLiteral("application"), QStringLiteral(EPOCH_DESKTOP_ID) },
        { QStringLiteral("service"), service },
        { QStringLiteral("account"), account },
    };
}

bool valid_hex_slot(StringView slot)
{
    if (slot.length() != 32)
        return false;
    for (auto byte : slot.bytes()) {
        if (!is_ascii_hex_digit(byte))
            return false;
    }
    return true;
}

class SecretOperation;

// One keyring operation at a time: two first-time unlocks of the same store must not
// each create a different key, and the owner sees at most one keyring prompt.
QList<SecretOperation*>& operation_queue()
{
    static QList<SecretOperation*> queue;
    return queue;
}

class SecretOperation : public PromptReceiver {
public:
    explicit SecretOperation(QObject* parent = QCoreApplication::instance())
        : PromptReceiver(parent)
        , m_bus(QDBusConnection::sessionBus())
    {
        ensure_meta_types();
    }

    ~SecretOperation() override
    {
        release();
        disconnect_prompt();
        close_session();
    }

    void begin()
    {
        operation_queue().append(this);
        if (operation_queue().size() == 1)
            start();
    }

private:
    void start()
    {
        if (!QCoreApplication::instance() || !m_bus.isConnected()) {
            finish_failure();
            return;
        }
        call(
            dbus_service(),
            dbus_path(),
            dbus_interface(),
            QStringLiteral("StartServiceByName"),
            { secret_service(), QVariant::fromValue(static_cast<quint32>(0)) },
            [this](QDBusMessage const&) {
                call(
                    dbus_service(),
                    dbus_path(),
                    dbus_interface(),
                    QStringLiteral("GetNameOwner"),
                    { secret_service() },
                    [this](QDBusMessage const& reply) {
                        if (reply.arguments().isEmpty()) {
                            fail();
                            return;
                        }
                        m_owner = reply.arguments().at(0).toString();
                        if (m_owner.isEmpty()) {
                            fail();
                            return;
                        }
                        open_session();
                    });
            });
    }

    // Ends this operation's turn and starts the next queued one.
    void release()
    {
        auto& queue = operation_queue();
        bool was_running = !queue.isEmpty() && queue.first() == this;
        queue.removeOne(this);
        if (!was_running || queue.isEmpty())
            return;
        auto* next = queue.first();
        QMetaObject::invokeMethod(next, [next] { next->start(); }, Qt::QueuedConnection);
    }

protected:
    virtual void on_session_ready() = 0;
    virtual void on_fail() = 0;

    void fail()
    {
        if (m_finished)
            return;
        m_finished = true;
        disconnect_prompt();
        close_session();
        release();
        on_fail();
        deleteLater();
    }

    void finish_cleanup()
    {
        m_finished = true;
        disconnect_prompt();
        close_session();
        release();
        deleteLater();
    }

    template<typename Callback>
    void call(QString const& service, QString const& path, QString const& iface, QString const& method, QVariantList const& args, Callback cb)
    {
        if (m_finished)
            return;
        auto msg = QDBusMessage::createMethodCall(service, path, iface, method);
        if (!args.isEmpty())
            msg.setArguments(args);
        auto pending = m_bus.asyncCall(msg);
        auto* watcher = new QDBusPendingCallWatcher(pending, this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, cb = move(cb)]() mutable {
            auto reply = watcher->reply();
            watcher->deleteLater();
            if (m_finished)
                return;
            if (reply.type() == QDBusMessage::ErrorMessage) {
                fail();
                return;
            }
            cb(reply);
        });
    }

    void wait_prompt(QDBusObjectPath const& prompt_path, Function<void(QVariant const&)> after)
    {
        if (m_finished)
            return;
        disconnect_prompt();
        m_prompt_path = prompt_path.path();
        m_on_prompt = move(after);
        bool connected = m_bus.connect(
            m_owner,
            m_prompt_path,
            prompt_interface(),
            QStringLiteral("Completed"),
            this,
            SLOT(on_prompt_completed(bool, QDBusVariant)));
        if (!connected) {
            fail();
            return;
        }
        // Prompt() may stay pending until the user answers; never start any timeout here.
        call(m_owner, m_prompt_path, prompt_interface(), QStringLiteral("Prompt"), { QStringLiteral("") }, [](QDBusMessage const&) { });
    }

    void search_items(QString const& service, QString const& account, Function<void(QList<QDBusObjectPath> unlocked, QList<QDBusObjectPath> locked)> after)
    {
        call(
            m_owner,
            secret_service_path(),
            secret_service_interface(),
            QStringLiteral("SearchItems"),
            { QVariant::fromValue(make_attributes(service, account)) },
            [this, after = move(after)](QDBusMessage const& reply) mutable {
                if (reply.arguments().size() < 2) {
                    fail();
                    return;
                }
                auto unlocked = qdbus_cast<QList<QDBusObjectPath>>(reply.arguments().at(0));
                auto locked = qdbus_cast<QList<QDBusObjectPath>>(reply.arguments().at(1));
                after(move(unlocked), move(locked));
            });
    }

    void unlock_object(QDBusObjectPath const& object, Function<void()> after)
    {
        QList<QDBusObjectPath> objects { object };
        call(
            m_owner,
            secret_service_path(),
            secret_service_interface(),
            QStringLiteral("Unlock"),
            { QVariant::fromValue(objects) },
            [this, object, after = move(after)](QDBusMessage const& reply) mutable {
                if (reply.arguments().size() < 2) {
                    fail();
                    return;
                }
                auto unlocked = qdbus_cast<QList<QDBusObjectPath>>(reply.arguments().at(0));
                auto prompt = qdbus_cast<QDBusObjectPath>(reply.arguments().at(1));
                if (prompt.path().isEmpty() || prompt.path() == QStringLiteral("/")) {
                    if (!unlocked.contains(object)) {
                        fail();
                        return;
                    }
                    after();
                    return;
                }
                wait_prompt(prompt, [this, object, after = move(after)](QVariant const& result) mutable {
                    auto done_paths = qdbus_cast<QList<QDBusObjectPath>>(result);
                    if (!done_paths.isEmpty() && !done_paths.contains(object)) {
                        fail();
                        return;
                    }
                    after();
                });
            });
    }

    void resolve_default_collection(Function<void(QDBusObjectPath)> after)
    {
        if (!m_default_collection.path().isEmpty()) {
            after(m_default_collection);
            return;
        }
        call(
            m_owner,
            secret_service_path(),
            secret_service_interface(),
            QStringLiteral("ReadAlias"),
            { QStringLiteral("default") },
            [this, after = move(after)](QDBusMessage const& reply) mutable {
                if (reply.arguments().isEmpty()) {
                    fail();
                    return;
                }
                auto collection = qdbus_cast<QDBusObjectPath>(reply.arguments().at(0));
                if (collection.path().isEmpty() || collection.path() == QStringLiteral("/")) {
                    fail();
                    return;
                }
                m_default_collection = collection;
                after(m_default_collection);
            });
    }

    void search_items_or_unlock(QString const& service, QString const& account, Function<void(QList<QDBusObjectPath> unlocked, QList<QDBusObjectPath> locked)> after)
    {
        auto after_ptr = std::make_shared<Function<void(QList<QDBusObjectPath>, QList<QDBusObjectPath>)>>(move(after));
        search_items(service, account, [this, service, account, after_ptr](QList<QDBusObjectPath> unlocked, QList<QDBusObjectPath> locked) mutable {
            if (!unlocked.isEmpty() || !locked.isEmpty()) {
                (*after_ptr)(move(unlocked), move(locked));
                return;
            }
            resolve_default_collection([this, service, account, after_ptr](QDBusObjectPath collection) mutable {
                call(
                    m_owner,
                    collection.path(),
                    dbus_props_interface(),
                    QStringLiteral("Get"),
                    { collection_interface(), QStringLiteral("Locked") },
                    [this, service, account, collection, after_ptr](QDBusMessage const& reply) mutable {
                        if (reply.arguments().isEmpty()) {
                            fail();
                            return;
                        }
                        auto variant = qdbus_cast<QDBusVariant>(reply.arguments().at(0)).variant();
                        if (!variant.toBool()) {
                            (*after_ptr)({}, {});
                            return;
                        }
                        unlock_object(collection, [this, service, account, after_ptr] {
                            search_items(service, account, [after_ptr](QList<QDBusObjectPath> post_unlocked, QList<QDBusObjectPath> post_locked) {
                                (*after_ptr)(move(post_unlocked), move(post_locked));
                            });
                        });
                    });
            });
        });
    }

    void unlock_default_collection(Function<void(QDBusObjectPath)> after)
    {
        resolve_default_collection([this, after = move(after)](QDBusObjectPath collection) mutable {
            call(
                m_owner,
                collection.path(),
                dbus_props_interface(),
                QStringLiteral("Get"),
                { collection_interface(), QStringLiteral("Locked") },
                [this, collection, after = move(after)](QDBusMessage const& reply) mutable {
                    if (reply.arguments().isEmpty()) {
                        fail();
                        return;
                    }
                    auto variant = qdbus_cast<QDBusVariant>(reply.arguments().at(0)).variant();
                    if (variant.toBool()) {
                        unlock_object(collection, [collection, after = move(after)]() mutable {
                            after(collection);
                        });
                        return;
                    }
                    after(collection);
                });
        });
    }

    void get_secret(QDBusObjectPath const& item, Function<void(QByteArray)> after)
    {
        call(
            m_owner,
            item.path(),
            item_interface(),
            QStringLiteral("GetSecret"),
            { QVariant::fromValue(m_session) },
            [this, after = move(after)](QDBusMessage const& reply) mutable {
                if (reply.arguments().isEmpty()) {
                    fail();
                    return;
                }
                auto secret = qdbus_cast<SecretServiceSecret>(reply.arguments().at(0));
                auto value = move(secret.value);
                secret.value.fill(0);
                ScopeGuard wipe_value = [&] { value.fill(0); };
                after(move(value));
            });
    }

    void create_item(QDBusObjectPath const& collection, QString const& service, QString const& account, QByteArray secret_bytes, QString const& content_type, bool replace, Function<void()> after)
    {
        QVariantMap properties;
        properties.insert(QStringLiteral("org.freedesktop.Secret.Item.Label"), QStringLiteral("%1 (%2)").arg(service, account));
        properties.insert(QStringLiteral("org.freedesktop.Secret.Item.Attributes"), QVariant::fromValue(make_attributes(service, account)));

        SecretServiceSecret secret {
            .session = m_session,
            .parameters = {},
            .value = move(secret_bytes),
            .content_type = content_type,
        };
        ScopeGuard wipe_secret = [&] { secret.value.fill(0); };

        auto msg = QDBusMessage::createMethodCall(m_owner, collection.path(), collection_interface(), QStringLiteral("CreateItem"));
        msg.setArguments({ properties, QVariant::fromValue(secret), replace });
        auto pending = m_bus.asyncCall(msg);
        secret.value.fill(0);

        auto* watcher = new QDBusPendingCallWatcher(pending, this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, after = move(after)]() mutable {
            auto reply = watcher->reply();
            watcher->deleteLater();
            if (m_finished)
                return;
            if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().size() < 2) {
                fail();
                return;
            }
            auto prompt = qdbus_cast<QDBusObjectPath>(reply.arguments().at(1));
            if (prompt.path().isEmpty() || prompt.path() == QStringLiteral("/")) {
                after();
                return;
            }
            wait_prompt(prompt, [after = move(after)](QVariant const&) mutable { after(); });
        });
    }

    QString const& owner() const { return m_owner; }
    bool finished() const { return m_finished; }

private:
    virtual void handle_prompt_completed(bool dismissed, QDBusVariant const& result) override
    {
        auto after = move(m_on_prompt);
        m_on_prompt = nullptr;
        disconnect_prompt();
        if (m_finished)
            return;
        if (dismissed || !after) {
            fail();
            return;
        }
        after(result.variant());
    }

    void finish_failure()
    {
        m_finished = true;
        release();
        on_fail();
        if (QCoreApplication::instance())
            deleteLater();
        else
            delete this;
    }

    void open_session()
    {
        call(
            m_owner,
            secret_service_path(),
            secret_service_interface(),
            QStringLiteral("OpenSession"),
            { QStringLiteral("plain"), QVariant::fromValue(QDBusVariant(QStringLiteral(""))) },
            [this](QDBusMessage const& reply) {
                if (reply.arguments().size() < 2) {
                    fail();
                    return;
                }
                m_session = qdbus_cast<QDBusObjectPath>(reply.arguments().at(1));
                if (m_session.path().isEmpty() || m_session.path() == QStringLiteral("/")) {
                    fail();
                    return;
                }
                on_session_ready();
            });
    }

    void disconnect_prompt()
    {
        if (!QCoreApplication::instance() || !m_bus.isConnected() || m_prompt_path.isEmpty() || m_owner.isEmpty())
            return;
        m_bus.disconnect(
            m_owner,
            m_prompt_path,
            prompt_interface(),
            QStringLiteral("Completed"),
            this,
            SLOT(on_prompt_completed(bool, QDBusVariant)));
        m_prompt_path.clear();
        m_on_prompt = nullptr;
    }

    void close_session()
    {
        if (!QCoreApplication::instance() || !m_bus.isConnected() || m_session.path().isEmpty() || m_owner.isEmpty())
            return;
        auto msg = QDBusMessage::createMethodCall(m_owner, m_session.path(), session_interface(), QStringLiteral("Close"));
        m_bus.asyncCall(msg);
        m_session = QDBusObjectPath();
    }

    QDBusConnection m_bus;
    QString m_owner;
    QDBusObjectPath m_session;
    QDBusObjectPath m_default_collection;
    QString m_prompt_path;
    Function<void(QVariant const&)> m_on_prompt;
    bool m_finished { false };
};

class UnlockKeyOp final : public SecretOperation {
public:
    using UseKey = Function<void(String const& slot, ReadonlyBytes key, bool created)>;

    UnlockKeyOp(QString service, String slot, bool create, UseKey use_key, Function<void()> on_error)
        : m_service(move(service))
        , m_slot(move(slot))
        , m_create(create)
        , m_use_key(move(use_key))
        , m_on_error(move(on_error))
    {
    }

    ~UnlockKeyOp() override
    {
        if (!m_pending_key.is_empty())
            secure_zero(m_pending_key.data(), m_pending_key.size());
    }

protected:
    void on_session_ready() override
    {
        auto account = qstring_from_sv(m_slot.bytes_as_string_view());
        search_items_or_unlock(m_service, account, [this, account](QList<QDBusObjectPath> unlocked, QList<QDBusObjectPath> locked) {
            if (!unlocked.isEmpty()) {
                read_and_finish(unlocked.first(), m_create);
                return;
            }
            if (!locked.isEmpty()) {
                auto item = locked.first();
                unlock_object(item, [this, item] { read_and_finish(item, m_create); });
                return;
            }
            if (!m_create) {
                fail();
                return;
            }
            auto key = ByteBuffer::create_zeroed(32);
            if (key.is_error()) {
                fail();
                return;
            }
            m_pending_key = key.release_value();
            fill_with_random(m_pending_key.bytes());
            unlock_default_collection([this, account](QDBusObjectPath collection) {
                QByteArray raw(reinterpret_cast<char const*>(m_pending_key.data()), static_cast<qsizetype>(m_pending_key.size()));
                ScopeGuard wipe_raw = [&] { raw.fill(0); };
                create_item(collection, m_service, account, move(raw), QStringLiteral("application/octet-stream"), false, [this] {
                    auto use = move(m_use_key);
                    auto slot = m_slot;
                    auto bytes = m_pending_key.bytes();
                    m_use_key = nullptr;
                    if (use)
                        use(slot, bytes, true);
                    secure_zero(m_pending_key.data(), m_pending_key.size());
                    m_pending_key.clear();
                    finish_cleanup();
                });
            });
        });
    }

    void on_fail() override
    {
        if (!m_pending_key.is_empty()) {
            secure_zero(m_pending_key.data(), m_pending_key.size());
            m_pending_key.clear();
        }
        auto cb = move(m_on_error);
        m_on_error = nullptr;
        if (cb)
            cb();
    }

private:
    void read_and_finish(QDBusObjectPath const& item, bool create_flag)
    {
        get_secret(item, [this, create_flag](QByteArray value) {
            ScopeGuard wipe = [&] { value.fill(0); };
            if (value.size() != 32) {
                fail();
                return;
            }
            auto use = move(m_use_key);
            auto slot = m_slot;
            m_use_key = nullptr;
            if (use)
                use(slot, { reinterpret_cast<u8 const*>(value.constData()), 32 }, create_flag);
            value.fill(0);
            finish_cleanup();
        });
    }

    QString m_service;
    String m_slot;
    bool m_create;
    UseKey m_use_key;
    Function<void()> m_on_error;
    ByteBuffer m_pending_key;
};

class ReadKeyOp final : public SecretOperation {
public:
    ReadKeyOp(String account, Function<void(Optional<ByteString>)> done)
        : m_account(move(account))
        , m_done(move(done))
    {
    }

protected:
    void on_session_ready() override
    {
        auto account = qstring_from_sv(m_account.bytes_as_string_view());
        search_items_or_unlock(QStringLiteral("Epoch Next AI"), account, [this](QList<QDBusObjectPath> unlocked, QList<QDBusObjectPath> locked) {
            if (!unlocked.isEmpty()) {
                read_and_deliver(unlocked.first());
                return;
            }
            if (!locked.isEmpty()) {
                auto item = locked.first();
                unlock_object(item, [this, item] { read_and_deliver(item); });
                return;
            }
            fail();
        });
    }

    void on_fail() override
    {
        auto cb = move(m_done);
        m_done = nullptr;
        if (cb)
            cb({});
    }

private:
    void read_and_deliver(QDBusObjectPath const& item)
    {
        get_secret(item, [this](QByteArray value) {
            ScopeGuard wipe = [&] { value.fill(0); };
            if (value.isEmpty() || value.size() > 4096) {
                fail();
                return;
            }
            auto cb = move(m_done);
            m_done = nullptr;
            ByteString secret = ByteString::copy(ReadonlyBytes { reinterpret_cast<u8 const*>(value.constData()), static_cast<size_t>(value.size()) });
            value.fill(0);
            finish_cleanup();
            if (cb)
                cb(move(secret));
        });
    }

    String m_account;
    Function<void(Optional<ByteString>)> m_done;
};

class SaveKeyOp final : public SecretOperation {
public:
    SaveKeyOp(String account, ByteBuffer secret, Function<void(bool)> done)
        : m_account(move(account))
        , m_secret(move(secret))
        , m_done(move(done))
    {
    }

    ~SaveKeyOp() override
    {
        if (!m_secret.is_empty())
            secure_zero(m_secret.data(), m_secret.size());
    }

protected:
    void on_session_ready() override
    {
        auto account = qstring_from_sv(m_account.bytes_as_string_view());
        unlock_default_collection([this, account](QDBusObjectPath collection) {
            QByteArray raw(reinterpret_cast<char const*>(m_secret.data()), static_cast<qsizetype>(m_secret.size()));
            secure_zero(m_secret.data(), m_secret.size());
            m_secret.clear();
            ScopeGuard wipe = [&] { raw.fill(0); };
            create_item(collection, QStringLiteral("Epoch Next AI"), account, move(raw), QStringLiteral("text/plain"), true, [this] {
                auto cb = move(m_done);
                m_done = nullptr;
                finish_cleanup();
                if (cb)
                    cb(true);
            });
        });
    }

    void on_fail() override
    {
        if (!m_secret.is_empty()) {
            secure_zero(m_secret.data(), m_secret.size());
            m_secret.clear();
        }
        auto cb = move(m_done);
        m_done = nullptr;
        if (cb)
            cb(false);
    }

private:
    String m_account;
    ByteBuffer m_secret;
    Function<void(bool)> m_done;
};

class RemoveKeyOp final : public SecretOperation {
public:
    RemoveKeyOp(String account, Function<void(bool)> done)
        : m_account(move(account))
        , m_done(move(done))
    {
    }

protected:
    void on_session_ready() override
    {
        auto account = qstring_from_sv(m_account.bytes_as_string_view());
        search_items_or_unlock(QStringLiteral("Epoch Next AI"), account, [this](QList<QDBusObjectPath> unlocked, QList<QDBusObjectPath> locked) {
            m_items = move(unlocked);
            if (locked.isEmpty()) {
                delete_next();
                return;
            }
            // The keyring refuses Delete on locked items; unlocking one opens its collection.
            auto first = locked.first();
            unlock_object(first, [this, locked] {
                m_items.append(locked);
                delete_next();
            });
        });
    }

    void on_fail() override
    {
        auto cb = move(m_done);
        m_done = nullptr;
        if (cb)
            cb(false);
    }

private:
    void delete_next()
    {
        if (finished())
            return;
        if (m_items.isEmpty()) {
            auto cb = move(m_done);
            m_done = nullptr;
            finish_cleanup();
            if (cb)
                cb(true);
            return;
        }
        auto item = m_items.takeFirst();
        call(owner(), item.path(), item_interface(), QStringLiteral("Delete"), {}, [this](QDBusMessage const& reply) {
            if (reply.arguments().isEmpty()) {
                fail();
                return;
            }
            auto prompt = qdbus_cast<QDBusObjectPath>(reply.arguments().at(0));
            if (prompt.path().isEmpty() || prompt.path() == QStringLiteral("/")) {
                delete_next();
                return;
            }
            wait_prompt(prompt, [this](QVariant const&) { delete_next(); });
        });
    }

    String m_account;
    Function<void(bool)> m_done;
    QList<QDBusObjectPath> m_items;
};

} // namespace

bool is_available()
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    auto* iface = bus.interface();
    if (!iface)
        return false;
    if (iface->isServiceRegistered(secret_service()).value())
        return true;
    auto activatable = iface->activatableServiceNames();
    return activatable.isValid() && activatable.value().contains(secret_service());
}

void unlock_recall_async(String const& slot, bool create, u64 owner, Function<void(u64)> done)
{
    auto complete = std::make_shared<Function<void(u64)>>(move(done));
    if (!valid_hex_slot(slot) || !QCoreApplication::instance()) {
        if (*complete)
            (*complete)(0);
        return;
    }
    auto* op = new UnlockKeyOp(
        QStringLiteral("Epoch Next Recall"),
        slot,
        create,
        [complete, owner](String const& s, ReadonlyBytes key, bool created) {
            auto ticket = Epoch::unlock_recall(s, key, created, owner);
            if (*complete)
                (*complete)(ticket);
        },
        [complete] {
            if (*complete)
                (*complete)(0);
        });
    op->begin();
}

void unlock_memories_async(String const& slot, bool create, u64 owner, Function<void(bool)> done)
{
    auto complete = std::make_shared<Function<void(bool)>>(move(done));
    if (!valid_hex_slot(slot) || !QCoreApplication::instance()) {
        if (*complete)
            (*complete)(false);
        return;
    }
    auto* op = new UnlockKeyOp(
        QStringLiteral("Epoch Next Memories"),
        slot,
        create,
        [complete, owner](String const& s, ReadonlyBytes key, bool created) {
            bool ok = Epoch::unlock_memories(s, key, created, owner);
            if (*complete)
                (*complete)(ok);
        },
        [complete] {
            if (*complete)
                (*complete)(false);
        });
    op->begin();
}

void unlock_passwords_async(String const& slot, bool create, Function<void(bool)> done)
{
    auto complete = std::make_shared<Function<void(bool)>>(move(done));
    if (!valid_hex_slot(slot) || !QCoreApplication::instance()) {
        if (*complete)
            (*complete)(false);
        return;
    }
    auto* op = new UnlockKeyOp(
        QStringLiteral("Epoch Next Safe Storage"),
        slot,
        create,
        [complete](String const& s, ReadonlyBytes key, bool created) {
            bool ok = Epoch::passwords_unlock(s, key, created);
            if (*complete)
                (*complete)(ok);
        },
        [complete] {
            if (*complete)
                (*complete)(false);
        });
    op->begin();
}

void read_async(String const& account, Function<void(Optional<ByteString>)> done)
{
    if (account.is_empty() || !QCoreApplication::instance()) {
        if (done)
            done({});
        return;
    }
    (new ReadKeyOp(account, move(done)))->begin();
}

void save_async(String const& account, ByteBuffer secret, Function<void(bool)> done)
{
    bool valid = !account.is_empty() && !secret.is_empty() && secret.size() <= 4096;
    if (valid) {
        for (auto byte : secret.bytes()) {
            if (byte <= ' ' || byte > '~') {
                valid = false;
                break;
            }
        }
    }
    if (!valid || !QCoreApplication::instance()) {
        if (!secret.is_empty())
            secure_zero(secret.data(), secret.size());
        if (done)
            done(false);
        return;
    }
    (new SaveKeyOp(account, move(secret), move(done)))->begin();
}

void remove_async(String const& account, Function<void(bool)> done)
{
    if (account.is_empty() || !QCoreApplication::instance()) {
        if (done)
            done(false);
        return;
    }
    (new RemoveKeyOp(account, move(done)))->begin();
}

void read_other(String const&, Function<void(Optional<ByteBuffer>)> done)
{
    auto complete = std::make_shared<Function<void(Optional<ByteBuffer>)>>(move(done));
    if (auto* app = QCoreApplication::instance()) {
        QMetaObject::invokeMethod(
            app,
            [complete] {
                if (*complete)
                    (*complete)({});
            },
            Qt::QueuedConnection);
        return;
    }
    if (*complete)
        (*complete)({});
}

}
