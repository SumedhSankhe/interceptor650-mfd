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
 * Checks, per theme and viewport: no horizontal overflow, no console errors or failed
 * requests, every image decodes, the demo loads simulated frames, keyboard access to the skip
 * link, mobile menu and timeline slider, and that theme and colourblind preferences use the
 * portfolio's localStorage keys.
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

async function check(browser, view) {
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

    await page.goto(BASE, { waitUntil: 'networkidle' });
    await page.waitForFunction(() => document.getElementById('demoFrame').src.startsWith('data:image/svg+xml'));

    const expectedTheme = view.storage.theme || view.scheme;
    async function checkReplayTheme(theme) {
        const palette = theme === 'dark' ? 'night' : 'day';
        const sources = await page.locator('.gallery-replays video source').evaluateAll(nodes =>
            nodes.map(node => node.getAttribute('src')));
        if (sources.length !== 4 || sources.some(src => !src.startsWith(`assets/ride-replays/${palette}/`))) {
            failures.push(`wrong ride replay sources for ${theme} theme: ${sources.join(', ')}`);
        }
        const hero = page.locator('.hero-visual img:visible');
        if (await hero.count() !== 1 || !await hero.evaluate((img, name) => img.classList.contains(name), `hero-${palette}`)) {
            failures.push(`wrong hero image for ${theme} theme`);
        }
    }
    await checkReplayTheme(expectedTheme);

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

    // Load lazy images and confirm every image decodes.
    await page.evaluate(() => document.querySelectorAll('img[loading="lazy"]').forEach((img) => { img.loading = 'eager'; }));
    await page.waitForFunction(() => Array.from(document.images).every((img) => img.complete), null, { timeout: 15000 });
    const broken = await page.evaluate(() => Array.from(document.images)
        .filter((img) => img.getAttribute('src') && img.naturalWidth === 0 && !img.closest('dialog')).map((img) => img.src));
    broken.forEach((src) => failures.push(`image did not decode: ${src.slice(0, 80)}`));

    // The simulator identifies synthetic data and the hero identifies the ride replay.
    const labels = await page.evaluate(() => ({
        banner: document.querySelector('.demo-banner').innerText,
        hero: document.querySelector('.hero-caption').innerText,
        alt: document.getElementById('demoFrame').alt,
    }));
    if (!/simulated/i.test(labels.banner) || !/logged ride data/i.test(labels.hero) || !/simulated/i.test(labels.alt)) {
        failures.push('simulated-data label missing');
    }
    // Telemetry readouts always state their quality, so simulated values never read as measurements.
    const readouts = await page.$$eval('#demoReadouts dd', (items) => items.slice(0, 3).map((item) => item.textContent));
    if (!readouts.every((text) => /\bsim\b|missing|stale|unsupported/.test(text))) failures.push(`readout labels: ${readouts}`);

    if (SHOTS) {
        fs.mkdirSync(SHOTS, { recursive: true });
        await page.screenshot({ path: path.join(SHOTS, `${view.name}.jpg`), fullPage: true, type: 'jpeg', quality: 60 });
    }

    // Keyboard: the first Tab reaches the skip link, which moves focus to the main content.
    await page.evaluate(() => window.scrollTo(0, 0));
    await page.keyboard.press('Tab');
    if (await page.evaluate(() => document.activeElement.className) !== 'skip-to-main') failures.push('first Tab does not reach the skip link');

    // Timeline slider responds to arrow keys and announces the step.
    await page.focus('#demoStep');
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('ArrowRight');
    const step = await page.textContent('#demoStatus');
    if (!/^Step 3: Right-turn guidance/.test(step)) failures.push(`slider keyboard: ${step}`);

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
        if (!(await page.isVisible('#navLinks a[href="#demo"]'))) failures.push('menu links not visible');
        if (SHOTS) await page.screenshot({ path: path.join(SHOTS, `${view.name}-menu.jpg`), type: 'jpeg', quality: 80 });
        await page.keyboard.press('Escape');
        if (await page.getAttribute('#menuToggle', 'aria-expanded') !== 'false') failures.push('Escape did not close menu');
        if (await page.evaluate(() => document.activeElement.id) !== 'menuToggle') failures.push('focus not returned to menu button');
    }

    // Preference toggles write the portfolio's keys.
    await page.click('#colorblindToggle');
    await page.click('#themeToggle');
    await checkReplayTheme(expectedTheme === 'dark' ? 'light' : 'dark');
    const stored = await page.evaluate(() => ({ theme: localStorage.getItem('theme'), cb: localStorage.getItem('colorblindMode') }));
    if (!['light', 'dark'].includes(stored.theme) || !['true', 'false'].includes(stored.cb)) failures.push(`storage ${JSON.stringify(stored)}`);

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
            path: path.join(SHOTS, `${view.name}-demo.jpg`), type: 'jpeg', quality: 80,
            style: 'nav.site-nav{visibility:hidden}',
        });
    }

    await context.close();
    return { view: view.name, failures, external: [...new Set(external)] };
}

(async () => {
    const { chromium } = loadPlaywright();
    const browser = await chromium.launch();
    let failed = 0;
    try {
        for (const view of VIEWS) {
            const result = await check(browser, view);
            failed += result.failures.length;
            const blocked = result.external.length ? ` (blocked external: ${result.external.join(', ')})` : '';
            console.log(`${result.failures.length ? 'FAIL' : 'PASS'} ${result.view}${blocked}`);
            result.failures.forEach((failure) => console.log(`  - ${failure}`));
        }
    } finally {
        await browser.close();
    }
    if (failed) process.exit(1);
})();
