#pragma once
namespace editor_app {

class ImageCanvas;
struct ImageAnimation;   // decoded animation frames and their delays (GIF)


// Native image viewer.
//
// Windows' own codec set (WIC) decodes the image on a worker thread and the element
// paints it through the Direct2D canvas; no third-party decoder is involved, and no
// web view is created. Animated GIFs are composited frame by frame (WIC frames plus the
// GIF disposal rules) and played back on a UI timer. SVG goes through Direct2D's
// built-in SVG renderer (also on the worker) when the file only uses features it
// implements. Everything else (webp, avif, heic, SVG with text/CSS/masks/..., ...) keeps
// using the web viewer: EditorApp_ResolveFileOpenParas routes those to
// EditorAppType_Setting.
class EDITOR_APP_CLASS ImageApp : public BaseApp
{
public:
    explicit ImageApp(view* view_);
    ~ImageApp() override;

    std::string GetName() override { return "ImageApp"; }
    bool      Create(const EditorAppInitParas& paras) override;
    element*  GetEditorView() override;
    std::any  GetCmd(EditorAppGetCmd cmd) override;

private:
    // Asks the host to reopen the file with the web viewer: the native path could not
    // render it (broken file, a ".svg" that is not an SVG document, ...).
    void OnImageFailed();

    // Animation playback (GIF). The timer lives here, not in the view: the app is the
    // weak-pointer owner that knows when it has been destroyed.
    void StartAnimation(std::shared_ptr<ImageAnimation> animation);
    void ScheduleNextFrame();
    void StopAnimation();

    ImageCanvas* _canvas = nullptr;
    std::wstring _filePath;
    std::shared_ptr<ImageAnimation> _animation;
    size_t  _frameIndex = 0;
    int64_t _frameTask  = -1;   // TaskManager delay task, -1 when not scheduled
};

} // namespace editor_app
