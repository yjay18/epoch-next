/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Isolated-world page logic for "Hide AI-marked content".
// Evaluates to an entry function invoked by LibWeb's isolated-world runner with:
//   (bootstrapJson, isAiMarkedImage, insertUserCSS, clearUserCSS)
// Keeping all helpers inside an isolated WrapperWorld prevents page scripts from reading,
// tampering with, or blocking CSS/attribute/image checks.
(function (bootstrapJson, isAiMarkedImage, insertUserCSS, clearUserCSS) {
    'use strict';

    if (typeof document !== 'object' || !document)
        return;

    let cfg = null;
    try {
        cfg = typeof bootstrapJson === 'string' ? JSON.parse(bootstrapJson) : bootstrapJson;
    } catch {
        cfg = null;
    }

    if (globalThis.__epochAiMarkedState) {
        if (!cfg || !cfg.enabled) {
            globalThis.__epochAiMarkedState.disable();
            return;
        }
        globalThis.__epochAiMarkedState.apply(cfg, isAiMarkedImage, insertUserCSS, clearUserCSS);
        return;
    }

    if (!cfg || !cfg.enabled) {
        if (typeof clearUserCSS === 'function') {
            try { clearUserCSS(); } catch {}
        }
        return;
    }

    function unwrapSearchUrl(rawUrl, baseHref) {
        let u;
        try {
            u = new URL(rawUrl, baseHref || 'https://localhost/');
        } catch {
            return '';
        }
        if (u.protocol !== 'http:' && u.protocol !== 'https:')
            return '';
        const h = u.hostname.toLowerCase().replace(/\.$/, '');
        const httpTarget = s => {
            try {
                const t = new URL(s);
                return (t.protocol === 'http:' || t.protocol === 'https:') ? t.href : '';
            } catch {
                return '';
            }
        };
        if (u.pathname === '/url' && (u.searchParams.has('q') || u.searchParams.has('url'))) {
            const t = httpTarget(u.searchParams.get('q') || u.searchParams.get('url'));
            if (t) return t;
        }
        if (u.pathname === '/imgres') {
            const t = httpTarget(u.searchParams.get('imgrefurl') || u.searchParams.get('imgurl'));
            if (t) return t;
        }
        if (u.pathname.startsWith('/ck/a')) {
            const v = u.searchParams.get('u');
            if (v && v.startsWith('a1') && v.length > 2) {
                try {
                    const b64 = v.slice(2).replace(/-/g, '+').replace(/_/g, '/');
                    const bin = atob(b64);
                    const bytes = new Uint8Array(bin.length);
                    for (let i = 0; i < bin.length; i++)
                        bytes[i] = bin.charCodeAt(i);
                    const decoded = new TextDecoder().decode(bytes);
                    const t = httpTarget(decoded);
                    if (t) return t;
                } catch {}
            }
        }
        if (u.pathname.startsWith('/images/') && (u.searchParams.has('mediaurl') || u.searchParams.has('imgurl'))) {
            const t = httpTarget(u.searchParams.get('mediaurl') || u.searchParams.get('imgurl'));
            if (t) return t;
        }
        if ((u.pathname === '/l/' || u.pathname === '/l') && u.searchParams.has('uddg')) {
            const t = httpTarget(u.searchParams.get('uddg'));
            if (t) return t;
        }
        if (h === 'www.google.com' && u.pathname.startsWith('/search'))
            return '';
        return u.href;
    }

    function compileAiSites(list) {
        const hosts = new Set();
        const paths = new Map();
        if (!Array.isArray(list))
            return { hosts, paths };
        for (const raw of list) {
            const s = String(raw || '').trim().toLowerCase().replace(/^\.+/, '');
            if (!s || s[0] === '!')
                continue;
            const slash = s.indexOf('/');
            if (slash < 0) {
                hosts.add(s);
            } else {
                const host = s.slice(0, slash);
                const prefix = s.slice(slash);
                let arr = paths.get(host);
                if (!arr)
                    paths.set(host, arr = []);
                arr.push(prefix);
            }
        }
        return { hosts, paths };
    }

    function matchAiSite(rawUrl, compiled) {
        if (!rawUrl || !compiled || (!compiled.hosts.size && !compiled.paths.size))
            return false;
        let s = String(rawUrl).trim().toLowerCase();
        const scheme = s.indexOf('://');
        if (scheme >= 0) {
            const proto = s.slice(0, scheme);
            if (proto !== 'http' && proto !== 'https')
                return false;
            s = s.slice(scheme + 3);
        } else {
            return false;
        }
        if (s.startsWith('www.'))
            s = s.slice(4);
        const slash = s.indexOf('/'), q = s.indexOf('?'), hash = s.indexOf('#');
        let end = s.length;
        if (slash >= 0) end = Math.min(end, slash);
        if (q >= 0) end = Math.min(end, q);
        if (hash >= 0) end = Math.min(end, hash);
        let host = s.slice(0, end);
        const colon = host.indexOf(':');
        if (colon >= 0 && !host.startsWith('['))
            host = host.slice(0, colon);
        host = host.replace(/\.$/, '');
        if (!host)
            return false;
        const labels = host.split('.');
        for (let i = 0; i < labels.length; i++) {
            const cand = labels.slice(i).join('.');
            if (compiled.hosts.has(cand))
                return true;
        }
        if (compiled.paths.size) {
            const rest = hash >= 0 ? s.slice(end, hash) : s.slice(end);
            for (let i = 0; i < labels.length; i++) {
                const cand = labels.slice(i).join('.');
                const prefixes = compiled.paths.get(cand);
                if (!prefixes)
                    continue;
                const tail = rest.startsWith('/') ? rest : '/' + rest;
                const hp = cand + tail;
                for (const p of prefixes) {
                    const target = cand + p;
                    if (target.endsWith('/') && p.length > 1) {
                        const stem = target.slice(0, -1);
                        if (hp === stem || (hp.startsWith(stem) && '?#&'.includes(hp[stem.length])))
                            return true;
                    }
                    if (!hp.startsWith(target))
                        continue;
                    if (target.endsWith('/') || hp.length === target.length || '/?#&'.includes(hp[target.length]))
                        return true;
                }
            }
        }
        return false;
    }

    function isSearchImages(engine, loc) {
        if (!engine || !loc)
            return false;
        const p = new URLSearchParams(loc.search || '');
        const path = String(loc.pathname || '');
        if (engine === 'google')
            return p.get('udm') === '2' || p.get('tbm') === 'isch';
        if (engine === 'bing')
            return path === '/images' || path.startsWith('/images/');
        if (engine === 'ddg')
            return p.get('ia') === 'images' || p.get('iax') === 'images';
        return false;
    }

    const attr = 'data-a' + Math.random().toString(36).slice(2, 10);
    const SEARCH_CARDS = 'li.b_algo, li.b_ans, li[data-layout], article[data-testid="result"], [data-attrid="images universal"], [data-ri], [data-docid], .isv-r, .g, [data-snc], .MjjYud';
    const FEED_CARDS = 'ytd-rich-item-renderer, ytd-video-renderer, ytd-compact-video-renderer, shreddit-post, [data-test-id="pin"], article[data-testid="tweet"], [data-testid^="feedItem"]';

    let currentCfg = cfg;
    let builtIn = cfg.builtIn ? compileAiSites(cfg.builtIn) : null;
    let userSites = cfg.userSites ? compileAiSites(cfg.userSites) : null;
    let platforms = Array.isArray(cfg.platforms) ? cfg.platforms : [];
    let checkImageFn = isAiMarkedImage;
    let insertCssFn = insertUserCSS;
    let clearCssFn = clearUserCSS;
    let cssInjected = false;
    let timer = 0;
    let observer = null;
    let loadAttached = false;
    let active = true;

    const ensureCSS = () => {
        if (cssInjected || typeof insertCssFn !== 'function')
            return;
        cssInjected = true;
        try {
            insertCssFn(`[${attr}="hide"] { display: none !important; } [${attr}="blur"] { filter: blur(32px) !important; }`);
        } catch {}
    };

    const clearMarked = reason => {
        const selector = reason ? `[${attr}][${attr}-why="${reason}"]` : `[${attr}]`;
        for (const el of document.querySelectorAll(selector)) {
            el.removeAttribute(attr);
            el.removeAttribute(attr + '-why');
        }
    };

    const markWhy = (el, mode, reason) => {
        if (!el || el.nodeType !== 1 || el === document.documentElement || el === document.body)
            return;
        ensureCSS();
        if (el.getAttribute(attr) !== mode)
            el.setAttribute(attr, mode);
        if (el.getAttribute(attr + '-why') !== reason)
            el.setAttribute(attr + '-why', reason);
    };

    const anchorUrls = (engine, a) => {
        const urls = [];
        const baseHref = typeof location !== 'undefined' ? location.href : 'https://localhost/';
        const raw = a.getAttribute('href') || '';
        if (raw) {
            const unwrapped = unwrapSearchUrl(raw, baseHref);
            if (unwrapped)
                urls.push(unwrapped);
            try {
                const u = new URL(raw, baseHref);
                if (u.pathname === '/imgres') {
                    for (const k of ['imgrefurl', 'imgurl']) {
                        const v = u.searchParams.get(k);
                        if (v && /^https?:\/\//i.test(v))
                            urls.push(v);
                    }
                }
            } catch {}
        }
        if (engine === 'bing') {
            const mAttr = a.getAttribute('m');
            if (mAttr) {
                try {
                    const m = JSON.parse(mAttr);
                    if (typeof m.purl === 'string' && /^https?:\/\//i.test(m.purl))
                        urls.push(m.purl);
                    if (typeof m.murl === 'string' && /^https?:\/\//i.test(m.murl))
                        urls.push(m.murl);
                } catch {}
            }
        }
        return urls;
    };

    const searchContainer = (engine, a) => {
        if (a.closest('header, nav, [role="navigation"], #top_nav, #hdtb, #b_header'))
            return null;
        if (engine === 'bing')
            return a.closest('li.b_algo, li.b_ans, li[data-idx], li');
        if (engine === 'ddg')
            return a.closest('li[data-layout], li, article[data-testid="result"]');
        if (engine === 'google') {
            const specific = a.closest('[data-attrid="images universal"], [data-ri], [data-docid], .isv-r, .g, [data-snc], .MjjYud');
            if (specific)
                return specific;
            const up2 = a.parentElement && a.parentElement.parentElement;
            if (!up2 || /^(HTML|BODY|MAIN|OL|UL)$/i.test(up2.tagName) || /^(main|search|rso|center_col)$/i.test(up2.id))
                return null;
            return up2;
        }
        return null;
    };

    const feedItemFor = img => {
        // Search-engine result classes (.g, [data-ri], ...) are generic elsewhere: only match on search pages.
        const c = img.closest(currentCfg.search ? SEARCH_CARDS + ', ' + FEED_CARDS : FEED_CARDS);
        if (c)
            return c;
        if (currentCfg.search && (currentCfg.search === 'bing' || currentCfg.search === 'ddg')
            && !img.closest('header, nav, [role="navigation"], #top_nav, #hdtb, #b_header')) {
            const li = img.closest('li');
            if (li)
                return li;
        }
        const li = img.closest('li');
        if (li && li.querySelector('a[href*="/artworks/"], a[href*="/novel/"], a[href*="/pin/"], a[href*="/photo/"]'))
            return li;
        return null;
    };

    const applyImageResult = (img, marked) => {
        if (!marked || !img.isConnected)
            return;
        const item = feedItemFor(img);
        if (item)
            markWhy(item, 'hide', 'img');
        else
            markWhy(img, 'blur', 'img');
    };

    const scanSearch = () => {
        clearMarked('search');
        if (!currentCfg.search)
            return;
        const imagesTab = isSearchImages(currentCfg.search, typeof location !== 'undefined' ? location : null);
        for (const a of document.querySelectorAll('a[href]')) {
            const targets = anchorUrls(currentCfg.search, a);
            if (!targets.length)
                continue;
            let hit = false;
            for (const u of targets) {
                if (userSites && matchAiSite(u, userSites)) {
                    hit = true;
                    break;
                }
                if (imagesTab && builtIn && matchAiSite(u, builtIn)) {
                    hit = true;
                    break;
                }
            }
            if (!hit)
                continue;
            const box = searchContainer(currentCfg.search, a);
            if (box)
                markWhy(box, 'hide', 'search');
        }
    };

    const matchesMark = (el, rule) => {
        if (!rule.text)
            return true;
        const t = String(el.textContent || '').replace(/\s+/g, ' ').trim();
        return Array.isArray(rule.text) ? rule.text.includes(t) : t === rule.text;
    };

    const scanPlatforms = () => {
        clearMarked('plat');
        if (!platforms.length)
            return;
        for (const rule of platforms) {
            for (const item of document.querySelectorAll(rule.item)) {
                if (rule.require && !item.querySelector(rule.require))
                    continue;
                let hasMark = false;
                for (const m of item.querySelectorAll(rule.mark)) {
                    if (matchesMark(m, rule)) {
                        hasMark = true;
                        break;
                    }
                }
                if (!hasMark)
                    continue;
                const target = rule.target ? item.querySelector(rule.target) : item;
                if (target)
                    markWhy(target, rule.action === 'blur' ? 'blur' : 'hide', 'plat');
            }
        }
    };

    const scanImages = () => {
        if (!currentCfg.images || typeof checkImageFn !== 'function')
            return;
        for (const img of document.querySelectorAll('img')) {
            if (img.closest(`[${attr}="hide"]`))
                continue;
            if (!img.complete || !(img.naturalWidth > 0))
                continue;
            const src = img.currentSrc || img.src || '';
            if (!/^https?:\/\//i.test(src) || src.length > 4096)
                continue;
            const r = img.getBoundingClientRect();
            if (r.width < 200 || r.height < 200)
                continue;
            if (checkImageFn(img)) {
                applyImageResult(img, true);
            } else if (img.getAttribute(attr + '-why') === 'img') {
                img.removeAttribute(attr);
                img.removeAttribute(attr + '-why');
            }
        }
    };

    const scan = () => {
        timer = 0;
        if (!active || !document.documentElement)
            return;
        scanSearch();
        scanPlatforms();
        scanImages();
    };

    const soon = () => {
        if (active && !timer)
            timer = setTimeout(scan, 180);
    };

    const onLoadCapture = e => {
        if (e && e.target && e.target.tagName === 'IMG')
            soon();
    };

    const start = () => {
        if (!active || !document.documentElement)
            return;
        scan();
        if (observer) {
            observer.disconnect();
            observer = null;
        }
        observer = new MutationObserver(soon);
        observer.observe(document.documentElement, {
            childList: true,
            subtree: true,
            attributes: true,
            attributeFilter: ['href'],
        });
        if (!loadAttached) {
            document.addEventListener('load', onLoadCapture, true);
            loadAttached = true;
        }
    };

    const disable = () => {
        active = false;
        if (timer) {
            clearTimeout(timer);
            timer = 0;
        }
        if (observer) {
            observer.disconnect();
            observer = null;
        }
        if (loadAttached) {
            document.removeEventListener('load', onLoadCapture, true);
            loadAttached = false;
        }
        clearMarked(null);
        cssInjected = false;
        if (typeof clearCssFn === 'function') {
            try { clearCssFn(); } catch {}
        }
    };

    const apply = (nextCfg, nextCheckImage, nextInsertCSS, nextClearCSS) => {
        currentCfg = nextCfg;
        builtIn = nextCfg.builtIn ? compileAiSites(nextCfg.builtIn) : null;
        userSites = nextCfg.userSites ? compileAiSites(nextCfg.userSites) : null;
        platforms = Array.isArray(nextCfg.platforms) ? nextCfg.platforms : [];
        if (typeof nextCheckImage === 'function')
            checkImageFn = nextCheckImage;
        if (typeof nextInsertCSS === 'function')
            insertCssFn = nextInsertCSS;
        if (typeof nextClearCSS === 'function')
            clearCssFn = nextClearCSS;
        active = true;
        if (document.readyState !== 'loading')
            start();
    };

    globalThis.__epochAiMarkedState = { apply, disable };
    if (document.readyState === 'loading')
        document.addEventListener('DOMContentLoaded', start, { once: true });
    else
        start();
});
