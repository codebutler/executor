// Node does not populate Emscripten's guest ENV from process.env. Forward the
// rootless switch and Platinum visual-dump directory so the same Toolbox tests
// can run with or without the bridge and export rendered PPMs to the host.
Module.preRun = [function () {
    if (process.env.YORE_ROOTLESS_WINDOWS)
        ENV.YORE_ROOTLESS_WINDOWS = process.env.YORE_ROOTLESS_WINDOWS;
    if (process.env.PLATINUM_DUMP_DIR) {
        try { FS.mkdir('/platinum-dump'); } catch (e) {}
        ENV.PLATINUM_DUMP_DIR = '/platinum-dump';
    }
}];
Module.postRun = [function () {
    if (process.env.PLATINUM_DUMP_DIR) {
        var fs = require('fs');
        var path = require('path');
        fs.mkdirSync(process.env.PLATINUM_DUMP_DIR, { recursive: true });
        for (var name of FS.readdir('/platinum-dump')) {
            if (name === '.' || name === '..') continue;
            var data = FS.readFile('/platinum-dump/' + name);
            fs.writeFileSync(path.join(process.env.PLATINUM_DUMP_DIR, name), data);
        }
    }
}];
