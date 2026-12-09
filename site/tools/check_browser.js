/**
 * Browser checks and review screenshots for the assembled microsite.
 *
 * Uses the Playwright dependency of the simulator test suite (cd simulator && npm ci &&
 * npx playwright install chromium). Build and serve the site first:
 *
 *   python site/tools/build_site.py
 *   python -m http.server 8411 --bind 127.0.0.1 --directory build/site
 *   node site/tools/check_browser.js --base http://127.0.0.1:8411/interceptor650-mfd/ \
 *       [--screenshots site/screenshots]
 *
 * Every page is checked in every theme and viewport: no horizontal overflow, no console errors
 * or failed requests, every image decodes, keyboard access to the skip link and the mobile menu,
 * theme and colourblind preferences that use the portfolio's localStorage keys, and a navigation
 * link to the ride log viewer (viewer.html). The viewer also has its heading and privacy line checked.
 *
 * The front page (index.html) must also keep to its content rules: five clips in the palette of
 * the theme, three plain facts with no links, no dates and no generation names, and
 * nothing moving by itself when the viewer asks for reduced motion.
 *
 * The detail page (how-it-works.html) must also load the simulator's frames with their
 * simulated-data labels, and its timeline slider and image lightbox must work from the keyboard.
 */
'use strict';

const path = require('path');
const fs = require('fs');

function loadPlaywright() {
    const local = path.resolve(__dirname, '..', '..', 'simulator', 'node_modules', 'playwright');
    try { return require(local); } catch (error) { return require('playwright'); }
}

function option(name, fallback) {
    const index = process.argv.indexOf(name);
    return index === -1 ? fallback : process.argv[index + 1];
}

const BASE = option('--base', 'http://127.0.0.1:8411/interceptor650-mfd/');
const SHOTS = option('--screenshots', null);

const VIEWS = [
    { name: 'desktop-light', viewport: { width: 1440, height: 900 }, scheme: 'light', storage: { theme: 'light' } },
    { name: 'desktop-dark', viewport: { width: 1440, height: 900 }, scheme: 'dark', storage: { theme: 'dark' } },
    { name: 'desktop-colorblind-light', viewport: { width: 1440, height: 900 }, scheme: 'light', storage: { theme: 'light', colorblindMode: 'true' } },
    { name: 'desktop-colorblind-dark', viewport: { width: 1440, height: 900 }, scheme: 'dark', storage: { theme: 'dark', colorblindMode: 'true' } },
    { name: 'tablet-system-dark', viewport: { width: 820, height: 1180 }, scheme: 'dark', storage: {} },
    { name: 'mobile-light', viewport: { width: 390, height: 844 }, scheme: 'light', storage: { theme: 'light' }, mobile: true },
    { name: 'mobile-dark', viewport: { width: 390, height: 844 }, scheme: 'dark', storage: { theme: 'dark' }, mobile: true },
    { name: 'mobile-small-colorblind', viewport: { width: 320, height: 640 }, scheme: 'light', storage: { colorblindMode: 'true' }, mobile: true },
];

/** The ride log viewer: the shared checks, plus its heading and the statement that nothing is uploaded. */
async function checkViewer(page, view, failures, shotName) {
    await checkCommon(page, view, failures, shotName);
    if (!(await page.locator('h1#viewer-title').count())) failures.push('viewer has no heading');
    if (!(await page.locator('#dropzone input[type=file]').count())) failures.push('viewer has no file input');
    const privacy = await page.textContent('.viewer-privacy');
    if (!privacy || !privacy.includes('Nothing is uploaded')) failures.push('viewer does not state that nothing is uploaded');
}

const PAGES = [
    { name: 'front', path: '', check: checkFront },
    { name: 'how', path: 'how-it-works.html', check: checkDetail },
    { name: 'viewer', path: 'viewer.html', check: checkViewer },
];

// Front page content rule: no dates and no internal generation names in the visible copy.
const DATED = /\b(January|February|March|April|May|June|July|August|September|October|November|December)\b|\b20\d\d\b|\bGen ?\d/;

async function openPage(browser, view, target) {
    const failures = [];
    const context = await browser.newContext({
        viewport: view.viewport,
        colorScheme: view.scheme,
        reducedMotion: 'reduce',
        isMobile: Boolean(view.mobile),
        hasTouch: Boolean(view.mobile),
        deviceScaleFactor: 1,
    });
    await context.addInitScript((storage) => {
        if (sessionStorage.getItem('seeded')) return;
        localStorage.clear();
        Object.entries(storage).forEach(([key, value]) => localStorage.setItem(key, value));
        sessionStorage.setItem('seeded', '1');
    }, view.storage);
    const page = await context.newPage();
    page.on('console', (message) => { if (message.type() === 'error') failures.push(`console: ${message.text()}`); });
    page.on('pageerror', (error) => failures.push(`page error: ${error.message}`));
    page.on('requestfailed', (request) => {
        const url = request.url();
        // Switching themes replaces the video source and may cancel the previous media request.
        const canceledReplay = url.startsWith(BASE + 'assets/ride-replays/') &&
            request.resourceType() === 'media' && request.failure()?.errorText === 'net::ERR_ABORTED';
        if (!url.startsWith('data:') && !canceledReplay) failures.push(`request failed: ${url}`);
    });
    page.on('response', (response) => {
        if (response.status() >= 400) failures.push(`HTTP ${response.status()}: ${response.url()}`);
    });
    const external = [];
    await page.route('**/*', (route) => {
        const url = route.request().url();
        if (url.startsWith(BASE) || url.startsWith('data:')) return route.continue();
        external.push(url);
        return route.abort();
    });
    await page.goto(BASE + target.path, { waitUntil: 'networkidle' });
    return { context, page, failures, external };
}

/** Checks that apply to every page. */
async function checkCommon(page, view, failures, shotName) {
    const expectedTheme = view.storage.theme || view.scheme;
    const state = await page.evaluate(() => ({
        theme: document.documentElement.getAttribute('data-theme'),
        colorblind: document.documentElement.getAttribute('data-colorblind'),
        overflow: document.documentElement.scrollWidth - window.innerWidth,
        layoutWidth: window.innerWidth,
    }));
    // On mobile, overflowing content widens the layout viewport instead of scrolling.
    if (state.layoutWidth > view.viewport.width) failures.push(`layout viewport ${state.layoutWidth}px wider than ${view.viewport.width}px`);
    if (state.theme !== expectedTheme) failures.push(`theme ${state.theme}, expected ${expectedTheme}`);
    if ((state.colorblind === 'true') !== (view.storage.colorblindMode === 'true')) failures.push('colorblind attribute mismatch');
    if (state.overflow > 0) failures.push(`horizontal overflow ${state.overflow}px`);

    // The ride log viewer is reachable from every page's navigation.
    if (!(await page.locator('#navLinks a[href="viewer.html"]').count())) failures.push('navigation has no link to viewer.html');

    // Load lazy images and confirm every image decodes.
    await page.evaluate(() => document.querySelectorAll('img[loading="lazy"]').forEach((img) => { img.loading = 'eager'; }));
    await page.waitForFunction(() => Array.from(document.images).every((img) => img.complete), null, { timeout: 15000 });
    const broken = await page.evaluate(() => Array.from(document.images)
        .filter((img) => img.getAttribute('src') && img.naturalWidth === 0 && !img.closest('dialog')).map((img) => img.src));
    broken.forEach((src) => failures.push(`image did not decode: ${src.slice(0, 80)}`));

    if (SHOTS) {
        fs.mkdirSync(SHOTS, { recursive: true });
        await page.screenshot({ path: path.join(SHOTS, `${shotName}.jpg`), fullPage: true, type: 'jpeg', quality: 60 });
    }

    // Keyboard: the first Tab reaches the skip link.
    await page.evaluate(() => window.scrollTo(0, 0));
    await page.keyboard.press('Tab');
    if (await page.evaluate(() => document.activeElement.className) !== 'skip-to-main') failures.push('first Tab does not reach the skip link');

    // Mobile menu: opens, reports its state, closes with Escape and returns focus.
    const menuExpected = view.viewport.width <= 1080;
    const menuVisible = await page.isVisible('#menuToggle');
    if (menuExpected !== menuVisible) {
        const detail = await page.evaluate(() => [window.innerWidth, getComputedStyle(document.getElementById('menuToggle')).display]);
        failures.push(`menu button visible=${menuVisible}, expected ${menuExpected} (${detail})`);
    }
    if (menuVisible) {
        await page.click('#menuToggle');
        if (await page.getAttribute('#menuToggle', 'aria-expanded') !== 'true') failures.push('menu did not open');
        if (!(await page.locator('#navLinks a').first().isVisible())) failures.push('menu links not visible');
        if (SHOTS) await page.screenshot({ path: path.join(SHOTS, `${shotName}-menu.jpg`), type: 'jpeg', quality: 80 });
        await page.keyboard.press('Escape');
        if (await page.getAttribute('#menuToggle', 'aria-expanded') !== 'false') failures.push('Escape did not close menu');
        if (await page.evaluate(() => document.activeElement.id) !== 'menuToggle') failures.push('focus not returned to menu button');
    }
    return expectedTheme;
}

/** Preference toggles write the portfolio's keys. `afterToggle` runs with the new theme. */
async function checkToggles(page, expectedTheme, failures, afterToggle) {
    await page.click('#colorblindToggle');
    await page.click('#themeToggle');
    if (afterToggle) await afterToggle(expectedTheme === 'dark' ? 'light' : 'dark');
    const stored = await page.evaluate(() => ({ theme: localStorage.getItem('theme'), cb: localStorage.getItem('colorblindMode') }));
    if (!['light', 'dark'].includes(stored.theme) || !['true', 'false'].includes(stored.cb)) failures.push(`storage ${JSON.stringify(stored)}`);
}

async function checkFront(page, view, failures, shotName) {
    async function checkClipTheme(theme) {
        const palette = theme === 'dark' ? 'night' : 'day';
        const clips = await page.locator('video[data-night-poster]').evaluateAll(nodes => nodes.map(node => ({
            src: node.querySelector('source').getAttribute('src'),
            poster: node.getAttribute('poster'),
        })));
        if (clips.length !== 5 || clips.some(clip => !clip.src.startsWith(`assets/ride-replays/${palette}/`))) {
            failures.push(`wrong clip sources for ${theme} theme: ${clips.map(clip => clip.src).join(', ')}`);
        }
        if (clips.some(clip => clip.poster.endsWith('-night.jpg') !== (palette === 'night'))) {
            failures.push(`wrong clip posters for ${theme} theme`);
        }
    }

    const expectedTheme = await checkCommon(page, view, failures, shotName);
    await checkClipTheme(expectedTheme);

    const front = await page.evaluate(() => ({
        text: document.querySelector('main').innerText,
        hooks: document.querySelectorAll('.hooks li').length,
        hookLinks: document.querySelectorAll('.hooks a').length,
        detail: Boolean(document.querySelector('main a[href="how-it-works.html"]')),
        sections: document.querySelectorAll('main > header, main > section').length,
        introShown: getComputedStyle(document.querySelector('.hero-intro')).display !== 'none',
        moving: Array.from(document.querySelectorAll('video')).filter((video) => !video.paused).length,
        uncontrolled: Array.from(document.querySelectorAll('video')).filter((video) => !video.controls).length,
    }));
    const dated = front.text.match(DATED);
    if (dated) failures.push(`front page copy carries a date or generation name: "${dated[0]}"`);
    if (front.hooks !== 3 || front.hookLinks) {
        failures.push(`front page must state three plain facts with no links: ${front.hooks} facts, ${front.hookLinks} links`);
    }
    if (!front.detail) failures.push('front page does not link to how-it-works.html');
    if (front.sections !== 3) failures.push(`front page has ${front.sections} sections, expected 3`);
    // These checks run with reduced motion: nothing may move by itself, and every clip keeps its controls.
    if (front.introShown || front.moving || front.uncontrolled) {
        failures.push(`reduced motion: intro shown=${front.introShown}, clips playing=${front.moving}, clips without controls=${front.uncontrolled}`);
    }

    await checkToggles(page, expectedTheme, failures, checkClipTheme);
}

async function checkDetail(page, view, failures, shotName) {
    await page.waitForFunction(() => document.getElementById('demoFrame').src.startsWith('data:image/svg+xml'));
    const expectedTheme = await checkCommon(page, view, failures, shotName);

    // The simulator identifies its data as simulated.
    const labels = await page.evaluate(() => ({
        banner: document.querySelector('.demo-banner').innerText,
        alt: document.getElementById('demoFrame').alt,
    }));
    if (!/simulated/i.test(labels.banner) || !/simulated/i.test(labels.alt)) failures.push('simulated-data label missing');
    // Telemetry readouts always state their quality, so simulated values never read as measurements.
    const readouts = await page.$$eval('#demoReadouts dd', (items) => items.slice(0, 3).map((item) => item.textContent));
    if (!readouts.every((text) => /\bsim\b|missing|stale|unsupported/.test(text))) failures.push(`readout labels: ${readouts}`);

    // Timeline slider responds to arrow keys and announces the step.
    await page.focus('#demoStep');
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('ArrowRight');
    const step = await page.textContent('#demoStatus');
    if (!/^Step 3: Right-turn guidance/.test(step)) failures.push(`slider keyboard: ${step}`);

    await checkToggles(page, expectedTheme, failures);

    // Lightbox opens from the keyboard and closes with Escape.
    await page.focus('button.zoom');
    await page.keyboard.press('Enter');
    if (!(await page.evaluate(() => document.getElementById('lightbox').open))) failures.push('lightbox did not open');
    await page.keyboard.press('Escape');
    if (await page.evaluate(() => document.getElementById('lightbox').open)) failures.push('lightbox did not close');

    if (SHOTS) {
        // Last, because hiding the fixed navigation for the element capture can persist.
        // Undo the toggle checks so the capture shows this view's theme (timeline left at step 3).
        await page.evaluate(([theme, colorblind]) => {
            document.documentElement.setAttribute('data-theme', theme);
            if (colorblind) document.documentElement.setAttribute('data-colorblind', 'true');
            else document.documentElement.removeAttribute('data-colorblind');
            window.scrollTo(0, 0);
        }, [expectedTheme, view.storage.colorblindMode === 'true']);
        await page.locator('#demo').screenshot({
            path: path.join(SHOTS, `${shotName}-demo.jpg`), type: 'jpeg', quality: 80,
            style: 'nav.site-nav{visibility:hidden}',
        });
    }
}

(async () => {
    const { chromium } = loadPlaywright();
    const browser = await chromium.launch();
    let failed = 0;
    try {
        for (const target of PAGES) {
            for (const view of VIEWS) {
                const { context, page, failures, external } = await openPage(browser, view, target);
                const shotName = target.name === 'front' ? view.name : `${view.name}-${target.name}`;
                await target.check(page, view, failures, shotName);
                await context.close();
                failed += failures.length;
                const blocked = external.length ? ` (blocked external: ${[...new Set(external)].join(', ')})` : '';
                console.log(`${failures.length ? 'FAIL' : 'PASS'} ${target.name} ${view.name}${blocked}`);
                failures.forEach((failure) => console.log(`  - ${failure}`));
            }
        }
    } finally {
        await browser.close();
    }
    if (failed) process.exit(1);
})();
