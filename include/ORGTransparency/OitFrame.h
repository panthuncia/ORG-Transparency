#pragma once

#include <memory>

#include <ORGModuleServices/Modules/HostFrame.h>
#include <ORGModuleServices/Modules/SceneContracts.h>
#include <ORGTransparency/OitDebugViews.h>

namespace org::oit {

// What the transparency module reads of the host's frame, once per frame (the setup pass writes it into Oit::Frame). The host
// makes one per frame, when it makes the frame's host data, and carries it there (ORGModuleServices/Modules/HostFrame.h: its
// IHostExecutionData answers Get<std::shared_ptr<const org::oit::Frame>>()).
struct Frame {
    // The primary view's camera: its near and far planes bound the depth slices, its projection gives the early depth's
    // hardware depth, and providers without a camera of their own read it (OitPrimaryCamera). Without one, the last frame's
    // camera stays.
    bool hasPrimaryCamera = false;
    org::modules::scene::Camera primaryCamera{};
    DebugView debugView = DebugView::None;
};

// The frame an update, preparation or execution context's host data carries; null when there is none. Any thread.
inline std::shared_ptr<const Frame> ReadFrame(const org::IHostExecutionData* hostData) {
    return org::modules::ReadHostFrame<Frame>(hostData);
}

} // namespace org::oit
