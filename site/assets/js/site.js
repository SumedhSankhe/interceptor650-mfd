/**
 * Interceptor 650 MFD microsite — page behaviour.
 *
 * Theme and colourblind preferences use the same localStorage keys and attribute values as
 * sumedhsankhe.github.io ("theme" = light|dark, "colorblindMode" = "true"|"false"). The
 * microsite is served from the same origin, so a choice made on either site carries over.
 * The inline script in index.html applies the saved values before first paint; keep the two
 * in sync. This page sets no cookies and loads no analytics.
 */
(function () {
    'use strict';

    var html = document.documentElement;
    var VALID_THEMES = ['light', 'dark'];

    function read(key) {
        try { return window.localStorage.getItem(key); } catch (e) { return null; }
    }

    function write(key, value) {
        try { window.localStorage.setItem(key, value); } catch (e) { /* storage unavailable */ }
    }

    function withTransition(change) {
        html.classList.add('theme-transition');
        change();
        window.setTimeout(function () { html.classList.remove('theme-transition'); }, 500);
    }

    // ----- Theme ------------------------------------------------------------
    var themeToggle = document.getElementById('themeToggle');
    var themeIcon = document.getElementById('themeIcon');
    var darkQuery = window.matchMedia ? window.matchMedia('(prefers-color-scheme: dark)') : null;

    function currentTheme() {
        var saved = read('theme');
        if (VALID_THEMES.indexOf(saved) !== -1) return saved;
        return darkQuery && darkQuery.matches ? 'dark' : 'light';
    }

    var rideReplays = Array.from(document.querySelectorAll('.gallery-replays video'), function (video) {
        var source = video.querySelector('source');
        return {
            video: video,
            source: source,
            download: video.querySelector('a'),
            daySrc: source.getAttribute('src'),
            dayPoster: video.getAttribute('poster')
        };
    });

    function showTheme(theme) {
        html.setAttribute('data-theme', theme);
        rideReplays.forEach(function (replay) {
            var night = theme === 'dark';
            var src = night ? replay.source.dataset.nightSrc : replay.daySrc;
            if (src === replay.source.getAttribute('src')) return;
            replay.video.poster = night ? replay.video.dataset.nightPoster : replay.dayPoster;
            replay.source.src = src;
            replay.download.href = src;
            replay.video.load();
        });
        if (themeIcon) themeIcon.textContent = theme === 'dark' ? '◑' : '◐';
        if (themeToggle) {
            var label = 'Switch to ' + (theme === 'dark' ? 'light' : 'dark') + ' mode';
            themeToggle.setAttribute('aria-label', label);
            themeToggle.title = label;
            themeToggle.setAttribute('aria-pressed', String(theme === 'dark'));
        }
    }

    showTheme(currentTheme());
    if (themeToggle) {
        themeToggle.addEventListener('click', function () {
            var next = html.getAttribute('data-theme') === 'dark' ? 'light' : 'dark';
            withTransition(function () { showTheme(next); });
            write('theme', next);
        });
    }
    if (darkQuery && darkQuery.addEventListener) {
        darkQuery.addEventListener('change', function (event) {
            if (VALID_THEMES.indexOf(read('theme')) === -1) showTheme(event.matches ? 'dark' : 'light');
        });
    }

    // ----- Colourblind-friendly palette ------------------------------------------
    var cbToggle = document.getElementById('colorblindToggle');

    function showColorblind(active) {
        if (active) html.setAttribute('data-colorblind', 'true');
        else html.removeAttribute('data-colorblind');
        if (cbToggle) {
            cbToggle.setAttribute('aria-pressed', String(active));
            cbToggle.title = active ? 'Disable colorblind-friendly mode' : 'Enable colorblind-friendly mode';
        }
    }

    showColorblind(read('colorblindMode') === 'true');
    if (cbToggle) {
        cbToggle.addEventListener('click', function () {
            var next = html.getAttribute('data-colorblind') !== 'true';
            withTransition(function () { showColorblind(next); });
            write('colorblindMode', String(next));
        });
    }

    // ----- Mobile menu --------------------------------------------------------------
    var menuToggle = document.getElementById('menuToggle');
    var navLinks = document.getElementById('navLinks');
    var menuIcon = document.getElementById('menuIcon');

    function setMenu(open, returnFocus) {
        if (!navLinks || !menuToggle) return;
        navLinks.classList.toggle('active', open);
        menuToggle.setAttribute('aria-expanded', String(open));
        menuToggle.setAttribute('aria-label', open ? 'Close menu' : 'Open menu');
        if (menuIcon) menuIcon.textContent = open ? '✕' : '☰';
        if (!open && returnFocus) menuToggle.focus();
    }

    if (menuToggle && navLinks) {
        menuToggle.addEventListener('click', function (event) {
            event.stopPropagation();
            setMenu(!navLinks.classList.contains('active'));
        });
        navLinks.addEventListener('click', function (event) {
            if (event.target.closest('a')) setMenu(false);
        });
        document.addEventListener('click', function (event) {
            if (navLinks.classList.contains('active') && !navLinks.contains(event.target)) setMenu(false);
        });
        document.addEventListener('keydown', function (event) {
            if (event.key === 'Escape' && navLinks.classList.contains('active')) setMenu(false, true);
        });
    }

    // ----- Current section in the navigation -------------------------------------------
    var sectionLinks = Array.prototype.slice.call(document.querySelectorAll('#navLinks a[href^="#"]'));
    if ('IntersectionObserver' in window && sectionLinks.length) {
        var byId = {};
        sectionLinks.forEach(function (link) { byId[link.getAttribute('href').slice(1)] = link; });
        var spy = new IntersectionObserver(function (entries) {
            entries.forEach(function (entry) {
                if (!entry.isIntersecting) return;
                sectionLinks.forEach(function (link) {
                    link.classList.remove('active');
                    link.removeAttribute('aria-current');
                });
                var active = byId[entry.target.id];
                if (active) {
                    active.classList.add('active');
                    active.setAttribute('aria-current', 'location');
                }
            });
        }, { rootMargin: '-45% 0px -50% 0px' });
        Object.keys(byId).forEach(function (id) {
            var section = document.getElementById(id);
            if (section) spy.observe(section);
        });
    }

    // ----- Fade-in on scroll (portfolio convention; skipped for reduced motion) -----------
    var reduceMotion = window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    var fading = document.querySelectorAll('.fade-in');
    if (!reduceMotion && 'IntersectionObserver' in window) {
        var reveal = new IntersectionObserver(function (entries) {
            entries.forEach(function (entry) {
                if (entry.isIntersecting) {
                    entry.target.classList.add('visible');
                    reveal.unobserve(entry.target);
                }
            });
        }, { rootMargin: '0px 0px -60px 0px' });
        Array.prototype.forEach.call(fading, function (element) { reveal.observe(element); });
    } else {
        Array.prototype.forEach.call(fading, function (element) { element.classList.add('visible'); });
    }

    // ----- Image lightbox (native <dialog>: focus trapping and Escape are built in) --------
    var dialog = document.getElementById('lightbox');
    if (dialog && typeof dialog.showModal === 'function') {
        var image = dialog.querySelector('img');
        var caption = dialog.querySelector('figcaption');
        var opener = null;
        document.querySelectorAll('button.zoom').forEach(function (button) {
            button.addEventListener('click', function () {
                var source = button.querySelector('img');
                opener = button;
                image.src = source.currentSrc || source.src;
                image.alt = source.alt;
                caption.textContent = button.getAttribute('data-caption') || source.alt;
                dialog.showModal();
            });
        });
        dialog.addEventListener('click', function (event) {
            if (event.target === dialog) dialog.close();
        });
        dialog.querySelector('.close').addEventListener('click', function () { dialog.close(); });
        dialog.addEventListener('close', function () {
            image.removeAttribute('src');
            if (opener) opener.focus();
        });
    } else {
        // Without <dialog> support the buttons open the image directly.
        document.querySelectorAll('button.zoom').forEach(function (button) {
            button.addEventListener('click', function () {
                window.location.href = button.querySelector('img').src;
            });
        });
    }
})();
