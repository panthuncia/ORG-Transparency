#pragma once

#include <memory>

#include <ORGModuleServices/Modules/SceneContracts.h>
#include <OIT/OitDebugViews.h>

namespace org { class IHostExecutionData; }

namespace oit {

// What the transparency module reads of the host's frame, once per frame (the setup pass writes it into Oit::Frame).
struct Frame {
    // The primary view's camera: its near and far planes bound the depth slices, its projection gives the early depth's
    // hardware depth, and providers without a camera of their own read it (OitPrimaryCamera). Without one, the last frame's
    // camera stays.
    bool hasPrimaryCamera = false;
    org::modules::scene::Camera primaryCamera{};
    DebugView debugView = DebugView::None;
};

// The host's frame for the transparency module's passes. hostData is the update context's host data. Any thread.
class IFrameSource {
public:
    virtual ~IFrameSource() = default;
    // Null when hostData carries no frame.
    virtual std::shared_ptr<const Frame> ReadFrame(const org::IHostExecutionData* hostData) const = 0;
};

} // namespace oit
