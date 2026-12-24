#pragma once

#include <vdriver/vdriver.h>

#include <atomic>
#include <memory>
#include <optional>

/* Shows every window of the program as a window of the compositor's, and the
 * menu bar as one more, to which the others belong. The program draws the
 * windows' frames itself. Where windows are is told both ways through xx-zones;
 * a compositor without it puts them where it likes.
 *
 * With --one-window the whole screen is one window instead. */
class WaylandWindowsDriver : public Executor::VideoDriver
{
public:
    WaylandWindowsDriver(Executor::IEventListener *listener, int& argc, char *argv[]);
    ~WaylandWindowsDriver() override;

    void runEventLoop() override;
    void endEventLoop() override;

    bool setMode(int width, int height, int bpp, bool grayscale_p) override;
    bool updateMode() override;
    void setTitle(const std::string& name) override;
    void setCursor(char *data, uint16_t mask[16], int hotX, int hotY) override;
    void setCursorVisible(bool visible) override;
    void noteUpdatesDone() override;
    void putScrap(Executor::OSType type, Executor::LONGINT length, char *p, int count) override;
    void zeroScrap() override;
    std::optional<bool> scrapNews() override;
    Executor::LONGINT getScrap(Executor::OSType type, Executor::Handle h) override;
    bool beginWindowDrag() override;
    bool windowDragged() override;

protected:
    void requestUpdate() override;

private:
    struct Desk;
    friend struct Desk;
    std::unique_ptr<Desk> desk_;

    /* Under mutex_. */
    void makeScreen(int width, int height, int bpp);
};
