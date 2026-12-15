'use strict';

// 波点音乐（Bodian / 酷我）MusicBridge 适配器。
// 协议移植自 CharlesPikachu/musicdl 的 musicdl/modules/sources/bodian.py
// （PolyForm Noncommercial 1.0.0）。只做搜索 + 取播放地址，无登录。

const crypto = require('node:crypto');

const PROVIDER = 'bodian';
const SEARCH_HOST = 'bd-api.kuwo.cn';
const SEARCH_PAGE_SIZE = 30;

// musicdl 的默认头：Dart/3.3 客户端。devid/qimei36 是一次性随机 md5（与原实现同）。
const DEV_ID = crypto.randomBytes(16).toString('hex');
const APP_HEADERS = {
    'user-agent': 'Dart/3.3 (dart:io)',
    plat: 'win',
    'accept-encoding': 'gzip',
    'api-ver': 'application/json',
    channel: 'W1',
    brand: 'Windows 11 Pro for Workstations',
    net: 'wifi',
    'content-type': 'application/json',
    ver: '1.1.5',
    svrver: '13',
    devid: DEV_ID,
    qimei36: DEV_ID,
};

// 非 DRM 的品质（musicdl MUSIC_QUALITIES 的 1/2/6）。7+ 是加密格式，不用。
const QUALITIES = {
    flac: { br: '2000kflac', format: 'flac', bitrate: 2000000, tier: 'lossless' },
    mp3_320: { br: '320kmp3', format: 'mp3', bitrate: 320000, tier: 'hq' },
    mp3_128: { br: '128kmp3', format: 'mp3', bitrate: 128000, tier: 'standard' },
};

// 宿主可能把全局音质档（lossless/hq/...）当 quality 传进来，做一层别名。
const QUALITY_ALIASES = {
    lossless: 'flac',
    hires: 'flac',
    master: 'flac',
    original: 'flac',
    auto: 'flac',
    hq: 'mp3_320',
    standard: 'mp3_128',
};

function normalizeQuality(quality) {
    const key = String(quality || '').trim().toLowerCase();
    if (QUALITIES[key]) return key;
    const alias = QUALITY_ALIASES[key];
    return alias && QUALITIES[alias] ? alias : 'flac';
}

function timeout(promise, ms, label) {
    let timer;
    return Promise.race([
        promise,
        new Promise((_, reject) => {
            timer = setTimeout(() => reject(new Error(PROVIDER + ': ' + label + ' timeout')), ms);
        }),
    ]).finally(() => clearTimeout(timer));
}

async function requestText(url, headers, ms) {
    const response = await timeout(fetch(url, { headers }), ms || 20000, 'request');
    const text = await response.text();
    if (!response.ok) {
        throw new Error(PROVIDER + ': upstream ' + response.status);
    }
    return text;
}

async function requestJson(url, headers, ms) {
    const text = await requestText(url, headers, ms);
    try {
        return JSON.parse(text);
    } catch (error) {
        throw new Error(PROVIDER + ': invalid response');
    }
}

function text(value) {
    return value === undefined || value === null ? '' : String(value);
}

function artistRefs(item) {
    const list = [];
    if (Array.isArray(item.artists)) {
        for (const entry of item.artists) {
            if (!entry) continue;
            const name = text(entry.name).trim();
            if (!name) continue;
            list.push({ id: text(entry.id), name: name.slice(0, 240) });
        }
    }
    if (!list.length && text(item.artist).trim()) {
        for (const name of text(item.artist).split(/\s*[\/&、,，]\s*/)) {
            const trimmed = name.trim();
            if (trimmed) list.push({ id: '', name: trimmed.slice(0, 240) });
        }
    }
    return list;
}

function trackFromSearch(item) {
    const id = text(item.id || item.rid || item.musicRid).trim();
    if (!id) return null;
    const title = text(item.name || item.songName || item.title).trim();
    const durationSeconds = Number(item.duration || 0);
    return {
        provider: PROVIDER,
        kind: 'song',
        id,
        key: PROVIDER + ':song:' + id,
        title: (title || ('波点音乐 ' + id)).slice(0, 500),
        artist: text(item.artist).trim().slice(0, 500),
        artists: artistRefs(item),
        creatorID: text(item.artistId),
        albumID: text(item.albumId),
        album: text(item.album).trim().slice(0, 500),
        cover: text(item.albumPic || item.albumPic120 || item.artistPic).trim(),
        description: '',
        wiki: '',
        date: text(item.releaseDate).slice(0, 40),
        duration: Number.isFinite(durationSeconds) ? Math.round(durationSeconds * 1000) : 0,
        trackCount: 0,
    };
}

function stubTrack(id) {
    return {
        provider: PROVIDER,
        kind: 'song',
        id,
        key: PROVIDER + ':song:' + id,
        title: '波点音乐 ' + id,
        artist: '',
        artists: [],
        creatorID: '',
        albumID: '',
        album: '',
        cover: '',
        description: '',
        wiki: '',
        date: '',
        duration: 0,
        trackCount: 0,
    };
}

function page(items, offset, more) {
    return { items, rawCount: items.length, total: offset + items.length, more };
}

async function search(textInput, kind, offset) {
    const query = text(textInput).trim();
    const start = Number.isFinite(Number(offset)) ? Math.max(0, Math.floor(Number(offset))) : 0;
    if (!query || (kind && kind !== 'song')) {
        return page([], start, false);
    }
    const pn = Math.floor(start / SEARCH_PAGE_SIZE);
    const url =
        'https://' + SEARCH_HOST + '/api/search/music/list?pn=' + pn +
        '&rn=' + SEARCH_PAGE_SIZE +
        '&keyword=' + encodeURIComponent(query) +
        '&correct=1&uid=-1&token=';
    const json = await requestJson(url, APP_HEADERS, 20000);
    const list = json && json.data && Array.isArray(json.data.resultList) ? json.data.resultList : [];
    const items = [];
    for (const row of list) {
        const track = trackFromSearch(row || {});
        if (track) items.push(track);
    }
    return page(items, start, items.length >= SEARCH_PAGE_SIZE);
}

function tianbaoUrl(id, br) {
    const user = 1000000 + Math.floor(Math.random() * 9000000);
    return (
        'https://mobi.kuwo.cn/mobi.s?f=web&user=' + user +
        '&source=kwplayerhd_ar_4.3.0.8_tianbao_T1A_qirui.apk' +
        '&type=convert_url_with_sign&br=' + encodeURIComponent(br) +
        '&rid=' + encodeURIComponent(id)
    );
}

function jiakongUrl(id, br) {
    const user = Math.floor(Math.random() * 4294967295);
    const loginUid = Math.floor(Math.random() * 4294967295);
    return (
        'https://nmobi.kuwo.cn/mobi.s?f=web&source=kwplayercar_ar_6.0.0.9_B_jiakong_vh.apk' +
        '&type=convert_url_with_sign&rid=' + encodeURIComponent(id) +
        '&br=' + encodeURIComponent(br) + '&user=' + user + '&loginUid=' + loginUid
    );
}

const TIANBAO_HEADERS = { 'User-Agent': 'Dart/2.19 (dart:io)', plat: 'ar', channel: 'aliopen' };
const JIAKONG_HEADERS = {
    'User-Agent': 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/143.0.0.0 Safari/537.36',
    Accept: '*/*',
};

function audioData(json) {
    const data = json && json.data;
    if (!data || !data.url) return null;
    return data;
}

async function resolveAudio(id, qualityKey) {
    const spec = QUALITIES[qualityKey];
    const candidates = [qualityKey];
    if (qualityKey === 'flac') candidates.push('mp3_320', 'mp3_128');
    else if (qualityKey === 'mp3_320') candidates.push('mp3_128');
    for (const key of candidates) {
        const candidate = QUALITIES[key];
        let data = null;
        try {
            data = audioData(await requestJson(tianbaoUrl(id, candidate.br), TIANBAO_HEADERS, 20000));
        } catch (error) {
            data = null;
        }
        if (!data) {
            try {
                data = audioData(await requestJson(jiakongUrl(id, candidate.br), JIAKONG_HEADERS, 20000));
            } catch (error) {
                data = null;
            }
        }
        if (data) {
            let url = text(data.url);
            if (url.startsWith('http://')) url = 'https://' + url.slice(7);
            const bitrate = Math.round(Number(data.bitrate || 0) * 1000);
            return {
                url,
                tier: candidate.tier,
                providerTier: candidate.br,
                format: text(data.format || candidate.format).toLowerCase(),
                bitrate: bitrate > 0 ? bitrate : candidate.bitrate,
                qualityId: key,
                ...(key === qualityKey ? {} : { qualityFallback: candidate.br }),
            };
        }
    }
    throw new Error('波点音乐：该曲目没有可用音源');
}

async function playback(value, quality) {
    const id = value && typeof value === 'object' ? text(value.id) : text(value);
    if (!id) throw new Error('波点音乐：缺少曲目 id');
    return resolveAudio(id.trim(), normalizeQuality(quality));
}

async function songInfo(id) {
    const url = 'https://m.kuwo.cn/newh5/singles/songinfoandlrc?musicId=' + encodeURIComponent(id);
    try {
        const json = await requestJson(url, {
            'User-Agent':
                'Mozilla/5.0 (iPhone; CPU iPhone OS 16_0 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/16.0 Mobile/15E148 Safari/604.1',
            Referer: 'https://m.kuwo.cn/yinyue/' + id,
            Accept: 'application/json, text/plain, */*',
        }, 15000);
        const info = json && json.data && json.data.songinfo ? json.data.songinfo : null;
        if (!info) return null;
        const track = stubTrack(id);
        track.title = (text(info.songName || info.name).trim() || track.title).slice(0, 500);
        track.artist = text(info.artist).trim().slice(0, 500);
        track.album = text(info.album).trim().slice(0, 500);
        track.cover = text(info.pic).trim();
        const seconds = Number(info.duration || 0);
        track.duration = Number.isFinite(seconds) && seconds > 0 ? Math.round(seconds * 1000) : 0;
        return track;
    } catch (error) {
        return null;
    }
}

async function songs(ids) {
    const list = Array.isArray(ids) ? ids : [];
    const out = [];
    for (const raw of list) {
        const id = text(raw).trim();
        if (!id) continue;
        out.push((await songInfo(id)) || stubTrack(id));
    }
    return out;
}

function createRuntime(host) {
    const manifest = (host && host.manifest) || {};
    const enabled = new Set(
        Object.entries(manifest.operations || {})
            .filter((entry) => entry[1] === true)
            .map((entry) => entry[0]),
    );
    const api = { search, songs, playback };
    return {
        async dispatchNative(operation, args) {
            if (!enabled.has(operation) || typeof api[operation] !== 'function') {
                const error = new Error('unsupported operation: ' + operation);
                error.code = 400;
                throw error;
            }
            return api[operation](...(args || []));
        },
        async dispatchRoute() {
            const error = new Error('unsupported route');
            error.code = 404;
            throw error;
        },
        async capabilities() {
            return manifest.capabilities || {};
        },
        async dispose() {},
    };
}

module.exports = { create: createRuntime };
