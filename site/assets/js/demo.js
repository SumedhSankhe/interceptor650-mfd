/**
 * Interactive instrument demonstration.
 *
 * This is a viewer, not a runtime. data/demo.json holds frames exported by
 * site/tools/export_demo.py from the existing host simulator: the C++ runtime fixture replays
 * the deterministic 18-step ride timeline and the existing Python renderers draw each display
 * mode and face. Nothing here computes telemetry; every value shown is simulated.
 */
(function () {
    'use strict';

    var root = document.getElementById('demo');
    var heroScreen = document.getElementById('heroScreen');
    if (!root && !heroScreen) return;

    var MODE_NAMES = { telemetry: 'Telemetry', navigation: 'Navigation', hybrid: 'Hybrid' };

    function svgSource(svg) {
        return 'data:image/svg+xml;charset=utf-8,' + encodeURIComponent(svg);
    }

    function frameImage(data, face, appearance, mode, step) {
        var faceFrames = data.frames[face];
        var shade = faceFrames[appearance] ? appearance : data.appearances[0];
        return data.svgs[faceFrames[shade][mode][step]];
    }

    function faceName(data, id) {
        for (var i = 0; i < data.faces.length; i += 1) {
            if (data.faces[i].id === id) return data.faces[i].name;
        }
        return id;
    }

    function showError(message) {
        if (root) {
            var body = root.querySelector('.demo-body');
            if (body) {
                body.innerHTML = '';
                var p = document.createElement('p');
                p.className = 'demo-error';
                p.textContent = message;
                body.appendChild(p);
            }
        }
        if (heroScreen) {
            var placeholder = heroScreen.querySelector('.bezel-placeholder');
            if (placeholder) placeholder.textContent = 'Simulated display unavailable';
        }
    }

    function setHero(data) {
        if (!heroScreen) return;
        // Step 3 (right-turn guidance) in the Warm minimalist face: a representative frame.
        var img = document.createElement('img');
        img.src = svgSource(frameImage(data, 'warm', 'day', 'hybrid', 3));
        img.alt = 'Simulated round display, Warm minimalist face in hybrid mode: right turn in 400 metres ' +
            'with mock oil temperature and voltage. Renderer output, not a photograph.';
        img.width = 466;
        img.height = 466;
        heroScreen.innerHTML = '';
        heroScreen.appendChild(img);
    }

    function value(reading, unit) {
        if (reading.value === null) return reading.display_value + ' (' + reading.quality.toLowerCase() + ')';
        var text = reading.display_value + ' ' + unit + ' · ' + reading.quality.toLowerCase();
        if (reading.source !== 'MOCK') text += ', ' + reading.source.toLowerCase() + ' source';
        // Fixture sources such as the board-side battery reading report VALID quality inside the
        // replay; the value is still synthetic.
        return reading.quality === 'SIMULATED' ? text : text + ' (simulated fixture)';
    }

    function setupDemo(data) {
        if (!root) return;
        var form = root.querySelector('form');
        var frame = document.getElementById('demoFrame');
        var range = document.getElementById('demoStep');
        var output = document.getElementById('demoStepOutput');
        var title = document.getElementById('demoStepTitle');
        var status = document.getElementById('demoStatus');
        var prev = document.getElementById('demoPrev');
        var next = document.getElementById('demoNext');
        var play = document.getElementById('demoPlay');
        var readouts = document.getElementById('demoReadouts');
        var last = data.steps.length - 1;
        var timer = null;

        range.max = String(last);
        range.disabled = false;
        [prev, next, play].forEach(function (button) { button.disabled = false; });
        form.querySelectorAll('input').forEach(function (input) { input.disabled = false; });

        function selected(name) {
            var input = form.querySelector('input[name="' + name + '"]:checked');
            return input ? input.value : null;
        }

        function row(label, text, flagged) {
            var wrapper = document.createElement('div');
            var dt = document.createElement('dt');
            var dd = document.createElement('dd');
            dt.textContent = label;
            dd.textContent = text;
            if (flagged) dd.className = 'flag';
            wrapper.appendChild(dt);
            wrapper.appendChild(dd);
            return wrapper;
        }

        function renderReadouts(step) {
            var d = step.diagnostics;
            var t = step.telemetry;
            var nav = step.navigation;
            var navText = nav.state + (nav.display_distance ? ' · ' + nav.display_distance : '') +
                (nav.exit_number !== null ? ' · exit ' + nav.exit_number : '');
            var rows = [
                row('Oil temperature', value(t[0], '°C'), t[0].value === null),
                row('Intake air', value(t[1], '°C'), t[1].value === null),
                row('Voltage', value(t[2], 'V'), t[2].value === null),
                row('Engine', d.engine + (d.rpm !== null ? ' · ' + d.rpm + ' rpm' : ''), d.engine === 'unknown'),
                row('ECU link', d.ecu, d.ecu !== 'connected'),
                row('Phone link', d.phone, d.phone !== 'connected'),
                row('Navigation', navText, nav.state !== 'active'),
                row('Recording', d.recording + ' · session ' + d.session + ' · ' + d.records + ' records',
                    d.recording !== 'recording'),
                row('Storage queue', d.queue_depth + ' of 4 · peak ' + d.queue_peak, d.queue_depth >= 4),
                row('Dropped samples', String(d.dropped_samples), d.dropped_samples > 0),
                row('Last storage result', d.last_error, d.last_error !== 'ok'),
                row('Recovery', d.recovery + (d.recovered_records ? ' · ' + d.recovered_records + ' records' : ''),
                    d.recovered_records > 0)
            ];
            readouts.innerHTML = '';
            rows.forEach(function (item) { readouts.appendChild(item); });
        }

        function update(announce) {
            var face = selected('face');
            var mode = selected('mode');
            var appearanceInputs = form.querySelectorAll('input[name="appearance"]');
            var singleAppearance = face === 'simulator';
            appearanceInputs.forEach(function (input) { input.disabled = singleAppearance; });
            var appearance = selected('appearance');
            var index = Number(range.value);
            var step = data.steps[index];

            frame.src = svgSource(frameImage(data, face, appearance, mode, index));
            frame.alt = faceName(data, face) + ' face, ' + MODE_NAMES[mode] + ' mode' +
                (singleAppearance ? '' : ', ' + appearance + ' palette') + '. Step ' + index + ': ' +
                step.title + '. Simulated data rendered by the project renderer.';
            output.value = index + ' / ' + last;
            range.setAttribute('aria-valuetext', 'Step ' + index + ' of ' + last + ': ' + step.title);
            title.textContent = 'Step ' + index + ' · ' + step.title;
            prev.disabled = index === 0;
            next.disabled = index === last;
            renderReadouts(step);
            if (announce) status.textContent = 'Step ' + index + ': ' + step.title + '. Simulated.';
        }

        function stop() {
            if (timer !== null) {
                window.clearInterval(timer);
                timer = null;
            }
            play.textContent = '▶';
            play.setAttribute('aria-label', 'Play timeline');
            play.setAttribute('aria-pressed', 'false');
        }

        function go(index) {
            range.value = String(Math.max(0, Math.min(last, index)));
            update(true);
        }

        form.addEventListener('change', function () { update(false); });
        form.addEventListener('submit', function (event) { event.preventDefault(); });
        range.addEventListener('input', function () { stop(); update(true); });
        prev.addEventListener('click', function () { stop(); go(Number(range.value) - 1); });
        next.addEventListener('click', function () { stop(); go(Number(range.value) + 1); });
        play.addEventListener('click', function () {
            if (timer !== null) { stop(); return; }
            if (Number(range.value) === last) go(0);
            play.textContent = '❚❚';
            play.setAttribute('aria-label', 'Pause timeline');
            play.setAttribute('aria-pressed', 'true');
            timer = window.setInterval(function () {
                if (Number(range.value) >= last) { stop(); return; }
                go(Number(range.value) + 1);
            }, 1800);
        });
        document.addEventListener('visibilitychange', function () { if (document.hidden) stop(); });

        update(false);
    }

    fetch('data/demo.json', { credentials: 'omit' })
        .then(function (response) {
            if (!response.ok) throw new Error('HTTP ' + response.status);
            return response.json();
        })
        .then(function (data) {
            setHero(data);
            setupDemo(data);
        })
        .catch(function () {
            showError('The simulated frames could not be loaded. Serve the site over HTTP ' +
                '(see site/README.md) or view the renderer screenshots in the gallery.');
        });
})();
