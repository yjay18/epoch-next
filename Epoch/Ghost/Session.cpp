/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/BrowsingSession.h>
#include <LibWebView/PermissionManager.h>

namespace WebView {

// Task views never join the private windows' shared session, even while the
// owner is controlling the task. Each view starts with an empty set of grants.
NonnullOwnPtr<PermissionManager> PermissionManager::create_for_epoch_task()
{
    auto manager = adopt_own(*new PermissionManager({}, {}));
    manager->m_camera_default = Web::Permissions::EffectiveState::Denied;
    manager->m_geolocation_default = Web::Permissions::EffectiveState::Denied;
    manager->m_microphone_default = Web::Permissions::EffectiveState::Denied;
    manager->m_notifications_default = Web::Permissions::EffectiveState::Denied;
    return manager;
}

NonnullRefPtr<BrowsingSession> BrowsingSession::create_for_epoch_task()
{
    auto session = create(IsPrivate::Yes);
    session->m_is_epoch_task = true;
    session->permission_manager = PermissionManager::create_for_epoch_task();
    return session;
}

}
