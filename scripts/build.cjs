// Android/Flutter 共用资源准备入口。
const fs = require('node:fs');
const path = require('node:path');
const { createHash } = require('node:crypto');
const { spawnSync } = require('node:child_process');
const root = path.resolve(__dirname, '..');
process.chdir(root);

const resourcesOnly = process.argv[2] === '--resources-only';
if (!resourcesOnly) {
    throw Error('Desktop Qt builds are no longer supported; use --resources-only');
}

const python = process.env.PYTHON || 'python3';
const androidBuild = process.env.RHINE_ANDROID_BUILD === '1';

/** 串行执行资源准备命令；参数不经过 Shell 解释。 */
function run(command, args = [], env = {}) {
    const result = spawnSync(command, args, {
        stdio: 'inherit',
        env: {
            ...process.env,
            ...env,
        },
        shell: false,
    });
    if (result.error) {
        throw result.error;
    }
    if (result.status !== 0) {
        throw Error(`${command} exited with ${result.status}`);
    }
}

/** 读取实际执行的 npm 版本，用于判断新版本才有的安全开关。 */
function npmVersion() {
    const cli = process.env.npm_execpath;
    const result = spawnSync(cli ? process.execPath : 'npm', cli ? [cli, '--version'] : ['--version'], {
        encoding: 'utf8',
    });
    return result.status === 0 ? result.stdout.trim() : '';
}

/**
 * npm 11.6 起默认拒绝安装 remote 类型的依赖，而部分插件锁定的上游 SDK 正是 codeload tarball。
 * 只对声明在根 package.json 的远程来源放行，旧版 npm 不传该参数。
 */
function npmRemoteArgs() {
    const [major, minor] = npmVersion().split('.').map(Number);
    return major > 11 || (major === 11 && minor >= 6) ? ['--allow-remote=root'] : [];
}

function npmCi(folder) {
    const args = [
        'ci',
        '--prefix',
        folder,
        '--omit=dev',
        '--ignore-scripts',
        '--no-audit',
        '--no-fund',
        ...npmRemoteArgs(),
    ];
    const cli = process.env.npm_execpath;
    if (cli) {
        run(process.execPath, [cli, ...args]);
    } else {
        run('npm', args);
    }
}

/** 准备字体、场景资源、锁定的桥接依赖与 Android/Flutter 共用资源。 */
function prepareResources() {
    fs.mkdirSync('output', {
        recursive: true,
    });
    run(python, ['scripts/check-qt-project.py']);
    run(python, ['scripts/export-assets.py']);
    run(python, ['scripts/bake-archive-lighting.py']);
    for (const file of fs.readdirSync('Assets/fonts')) {
        fs.copyFileSync(path.join('Assets/fonts', file), path.join('output/resources', file));
    }

    run(process.execPath, ['scripts/check-music-upstream.cjs']);
    const bridge = 'output/resources/MusicBridge';
    fs.mkdirSync(bridge, {
        recursive: true,
    });
    for (const name of fs.readdirSync(bridge)) {
        if (name !== 'node_modules') {
            fs.rmSync(path.join(bridge, name), { recursive: true, force: true });
        }
    }
    for (const file of [
        'worker.cjs',
        'plugin-control.cjs',
        'plugin-control-cli.cjs',
        'plugin-package.cjs',
        'ios-runtime.cjs',
        'android-web-apis.cjs',
        'ios-web-apis.cjs',
        'ios-system-trust.cjs',
        'lyrics-format.cjs',
        'lyrics-furigana.cjs',
        'lyrics-cantonese.cjs',
        'cantonese-dictionary.cjs',
        'lyrics-text.cjs',
        'lyrics-source.json',
        'LyricsKit-LICENSE',
        'package.json',
        'package-lock.json',
    ]) {
        fs.copyFileSync(path.join('MusicBridge', file), path.join(bridge, file));
    }
    fs.cpSync('MusicBridge/client', path.join(bridge, 'client'), {
        recursive: true,
    });
    // The Cantonese dictionary is shared by desktop and embedded mobile runtimes.
    fs.cpSync('MusicBridge/cantonese-data', path.join(bridge, 'cantonese-data'), {
        recursive: true,
    });
    fs.cpSync('MusicBridge/core', path.join(bridge, 'core'), {
        recursive: true,
    });
    fs.cpSync('MusicBridge/plugins', path.join(bridge, 'plugins'), {
        recursive: true,
    });
    // 构建期第三方插件（local-plugins）：bundle-bridge → package-resources → Android assets。
    // 之前只复制 plugins（descriptor），本地插件从不进包，worker 的 local-plugins 扫描永远为空。
    if (fs.existsSync('MusicBridge/local-plugins')) {
        fs.cpSync('MusicBridge/local-plugins', path.join(bridge, 'local-plugins'), {
            recursive: true,
        });
    }

    const dependencyHash = createHash('sha256')
        .update(fs.readFileSync(path.join(bridge, 'package.json')))
        .update(fs.readFileSync(path.join(bridge, 'package-lock.json')))
        .digest('hex');
    const stamp = path.join(bridge, 'node_modules', '.rhine-lock.sha256');
    const installedHash = fs.existsSync(stamp) ? fs.readFileSync(stamp, 'utf8') : '';
    if (installedHash !== dependencyHash) {
        npmCi(bridge);
        fs.writeFileSync(stamp, dependencyHash);
    }

    // Android/Flutter 使用 libnode.so 或嵌入运行时，不需要独立 Node 可执行文件。
    if (androidBuild) {
        return;
    }
    console.warn('RHINE_ANDROID_BUILD is not set; shared resources were prepared without a Node executable.');
}

prepareResources();
console.log('Resources prepared');
