# SPDX-License-Identifier: GPL-3.0-or-later
"""Run a PS Vita version in the emulator Vita3K for a test: python tools/vita_run.py GAME SECONDS [--shaders] [-- ARGS]

Unpacks build/vita/NAME.vpk into the emulator's ux0, copies the game's file once, writes ARGS (options of src/host/main.c, and
"stats") to the data folder's args.txt, and ends the emulator after SECONDS or when the game ends. Prints the log;
pictures (--shot FRAME:ux0:data/NAME/x.ppm) come to build/vita/run/GAME as PNG. --shaders: fetches the compiled GPU programs."""
import glob, os, shutil, subprocess, sys, time, zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_vita, games                            # noqa: E402,E401

# a copy of the emulator with a data folder of its own (pref-path in its config.yml): build/emu/app and build/emu/data
EMU = os.path.join(games.ROOT, 'build', 'emu', 'app', 'Vita3K.exe')
UX0 = os.path.join(games.ROOT, 'build', 'emu', 'data', 'ux0')


def main():
    a = sys.argv[1:]
    extra = a[a.index('--') + 1:] if '--' in a else []
    a = a[:a.index('--')] if '--' in a else a
    dev, game, seconds = '--shaders' in a, a[0], float(a[1])
    title, name = build_vita.TITLE_ID[game], build_vita.DATA[game]
    app, data = os.path.join(UX0, 'app', title), os.path.join(UX0, 'data', name)
    os.makedirs(data, exist_ok=True)
    with zipfile.ZipFile(os.path.join(games.ROOT, 'build', 'vita', name + ('-shaders' if dev else '') + '.vpk')) as z:
        z.extractall(app)
    if not [f for f in os.listdir(data) if f.lower().endswith(('.bin', '.iso'))] and '--nofile' not in a:
        shutil.copy2(games.find([os.environ.get('STRIKE_GAMES', os.path.join(games.ROOT, '_references'))])[game], data)
    for f in glob.glob(os.path.join(data, '*.ppm')) + [os.path.join(data, 'log.txt')]:
        if os.path.exists(f):
            os.remove(f)
    with open(os.path.join(data, 'args.txt'), 'w') as f:
        f.write(' '.join(extra))
    out = os.path.join(games.ROOT, 'build', 'vita', 'run', game)
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, 'emulator.log'), 'w') as log:
        p = subprocess.Popen([EMU, '--frontend', 'sdl', '-r', title], cwd=os.path.dirname(EMU), stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        end = time.time() + seconds
        while time.time() < end and p.poll() is None:
            time.sleep(.3)
        state = 'ended by itself, %s' % p.returncode if p.poll() is not None else 'still running'
        if p.poll() is None:
            p.kill()
            p.wait()
    print('emulator:', state)
    path = os.path.join(data, 'log.txt')
    print(open(path, errors='replace').read()[-6000:] if os.path.exists(path) else 'no log')
    for f in glob.glob(os.path.join(data, '*.ppm')):
        from PIL import Image
        Image.open(f).save(os.path.join(out, os.path.basename(f)[:-4] + '.png'))
        print('picture', os.path.basename(f))
    if dev:
        for f in glob.glob(os.path.join(data, 'shaders', '*.gxp')):
            shutil.copy2(f, os.path.join(games.ROOT, 'src', 'vita', 'shaders'))
            print('shader', os.path.basename(f), os.path.getsize(f))


if __name__ == '__main__':
    main()
