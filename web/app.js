// One page, drawn from three things: the last status from the controller, the
// saved routines, and which page the address bar asks for (#routines and so on).

const ZONES = ['Plants', 'Grass', 'Patio Grass', 'Front Lawn'];
const MAX_MINUTES = 20;
const MAX_STEPS = 16;
const POLL_MS = 5000;

const $ = selector => document.querySelector(selector);
const app = $('#app');
const timer = $('#timer');
const toast = $('#toast');

let conn = 'wait';      // wait, ok or lost
let status = null;      // Last answer from /api/status
let statusAt = 0;       // When it arrived, for counting down in between
let routines = null;    // null until loaded
let signIn = null;      // {setup} while signed out
let draft = null;       // The routine being edited, with its index
let confirmDelete = false;
let flipped = -1;       // Station whose switch should tip over on the next draw
let drawn = '';
let failures = 0;
let asked = 0;          // Counts status requests, so a slow old answer can't undo a newer one
let uploading = false;
let pollTimer, toastTimer;
let minutes = +localStorage.getItem('lastDurationMinutes') || 10;
let timerZone = 0;

// --- Small helpers ---

const escapeHtml = text => String(text).replace(/[&<>"]/g, c => `&#${c.charCodeAt()};`);
const clock = sec => `${sec / 60 | 0}:${String(sec % 60).padStart(2, 0)}`;
const clamp = n => Math.max(1, Math.min(MAX_MINUTES, n));
const total = steps => steps.reduce((sum, step) => sum + step.duration, 0);
const left = sec => Math.max(0, sec - Math.floor((Date.now() - statusAt) / 1000));
const page = () => signIn ? 'login' : location.hash.slice(1);

function say(text) {
    toast.textContent = text;
    toast.hidden = false;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => toast.hidden = true, 3500);
}

// --- Talking to the controller ---

async function api(path, body, request) {
    const response = await (request || fetch('/api/' + path, {
        method: body === undefined ? 'GET' : 'POST',
        headers: body === undefined ? {} : {'X-Autowater': 1},
        body: body && JSON.stringify(body),
        signal: AbortSignal.timeout(8000)
    }));
    if (response.status === 401) {
        signIn = await response.json();
        status = routines = null;
        timer.close();
        draw();
        throw 0; // The sign-in page says it all
    }
    if (!response.ok) throw await response.text();
    return response;
}

function setStatus(next) {
    status = next;
    statusAt = Date.now();
    conn = 'ok';
    failures = 0;
    draw();
}

async function poll(request) {
    clearTimeout(pollTimer);
    if (uploading) return;
    const mine = ++asked;
    try {
        const next = await (await api('status', undefined, request)).json();
        if (mine !== asked) return;
        setStatus(next);
        if (!routines) {
            // Old routines may still carry an order from the previous version
            routines = await (await api('routines')).json();
            draw();
        }
    } catch (error) {
        // One lost request is normal on Wi-Fi, two in a row is not
        if (mine !== asked) return;
        if (error !== 0 && (++failures > 1 || conn === 'wait')) {
            conn = 'lost';
            draw();
        }
    }
    clearTimeout(pollTimer);
    if (!signIn && !document.hidden) pollTimer = setTimeout(poll, conn === 'ok' && !failures ? POLL_MS : 2000);
}

// Runs a command. The controller answers with its new status.
async function command(path, zone = -1) {
    clearTimeout(pollTimer);
    const mine = ++asked;
    try {
        const next = await (await api(path)).json();
        if (mine !== asked) return;
        flipped = zone;
        setStatus(next);
        flipped = -1;
    } catch (error) {
        if (error !== 0) say(typeof error === 'string' ? error : 'That didn’t reach the controller. Try again.');
    }
    clearTimeout(pollTimer);
    if (!signIn) pollTimer = setTimeout(poll, 900); // By then the next step has started
}

async function storeRoutines(next, message) {
    try {
        routines = await (await api('routines', next)).json();
        draft = null;
        location.hash = 'routines';
        draw();
        say(message);
    } catch (error) {
        if (error !== 0) say(typeof error === 'string' ? error : 'The routine wasn’t saved. Try again.');
    }
}

// --- Buttons. data-do="name:1:2" calls actions.name(1, 2). ---

const relay = (zone, action) => command(`relay?id=${zone}&action=${action}`, zone);

const actions = {
    on: zone => status.relays[zone].rem || relay(zone, 'on'),
    off: zone => relay(zone, 'off'),
    start: index => command('routine/control?action=start&index=' + index).then(() => scrollTo(0, 0)),
    skip: () => command('routine/control?action=skip'),
    stop: () => command('routine/control?action=stop'),

    timer(zone, change = 0) {
        timerZone = zone;
        minutes = clamp(minutes + change);
        const focus = timer.contains(document.activeElement) && document.activeElement.dataset.do;
        const waits = status.run && status.run.steps[status.run.step].id !== zone;
        timer.innerHTML = `<div class="name">Water ${ZONES[zone]}</div>
            <div class="num"><button class="sq" data-do="timer:${zone}:-1" aria-label="One minute less">−</button>
            <output>${minutes} min</output>
            <button class="sq" data-do="timer:${zone}:1" aria-label="One minute more">+</button></div>
            <div class="btns"><button data-do="closeTimer">Cancel</button>
            <button class="b" data-do="startTimer">${waits ? 'Add to queue' : 'Start timer'}</button></div>`;
        if (!timer.open) timer.showModal();
        if (focus) timer.querySelector(`[data-do="${focus}"]`)?.focus();
    },
    closeTimer: () => timer.close(),
    startTimer() {
        timer.close();
        localStorage.setItem('lastDurationMinutes', minutes);
        const wasOff = !status.relays[timerZone].rem;
        command(`relay?id=${timerZone}&action=timed&duration=${minutes * 60}`, wasOff ? timerZone : -1);
    },

    edit(index) {
        const routine = routines[index] || {name: '', steps: []};
        draft = {index, name: routine.name, steps: routine.steps.map(step => ({...step}))};
        confirmDelete = false;
        location.hash = 'edit';
    },
    addStep(id) {
        if (draft.steps.length === MAX_STEPS) return say(`A routine can have up to ${MAX_STEPS} steps.`);
        draft.steps.push({id, duration: 5});
        draw();
    },
    removeStep(index) {
        draft.steps.splice(index, 1);
        draw();
    },
    minutes(index, change) {
        draft.steps[index].duration = clamp(draft.steps[index].duration + change);
        draw();
    },
    save() {
        const next = [...routines];
        next[draft.index] = {name: draft.name.trim() || 'Untitled routine', steps: draft.steps};
        storeRoutines(next, 'Routine saved');
    },
    remove() {
        if (confirmDelete) return storeRoutines(routines.filter((_, i) => i !== draft.index), 'Routine deleted');
        confirmDelete = true;
        draw();
    },

    async signOut(everywhere) {
        try {
            await api('logout' + (everywhere ? '?all=1' : ''), null);
        } catch (error) {
            if (error !== 0) return say('That didn’t reach the controller. Try again.');
        }
        poll();
    },
    pick: type => $('#file' + type).click()
};

document.onclick = event => {
    const button = event.target.closest('[data-do]');
    if (button) {
        const [name, ...args] = button.dataset.do.split(':');
        actions[name](...args.map(Number));
    } else if (event.target === timer) {
        timer.close();
    }
};

document.oninput = event => {
    if (event.target.id === 'name') draft.name = event.target.value;
};

document.onsubmit = async event => {
    event.preventDefault();
    const {password, remember} = event.target;
    try {
        await api('login', {password: password.value, remember: remember.checked});
        signIn = null;
        conn = 'wait';
        poll();
    } catch (error) {
        say(typeof error === 'string' ? error : 'Can’t reach the controller. Try again.');
    }
};

// --- Updates ---

document.onchange = async event => {
    const file = event.target.files?.[0];
    if (!file) return;
    event.target.value = '';
    const firmware = event.target.id === 'file0';
    // Every ESP32 firmware file starts with this byte
    const looksLikeFirmware = new Uint8Array(await file.slice(0, 1).arrayBuffer())[0] === 0xE9;
    if (firmware !== looksLikeFirmware) return say(firmware ? 'That isn’t a firmware file.' : 'That isn’t a web pages file.');
    if (!confirm(`Install ${file.name}? Watering stops and the controller restarts.`)) return;

    const progress = $('progress');
    progress.hidden = false;
    uploading = true;
    const xhr = new XMLHttpRequest();
    const failed = message => {
        uploading = false;
        progress.hidden = true;
        say(message);
        poll();
    };
    xhr.open('POST', '/api/ota?type=' + (firmware ? 'app' : 'spiffs'));
    xhr.setRequestHeader('X-Autowater', 1);
    xhr.upload.onprogress = e => progress.value = e.loaded / e.total;
    xhr.onerror = () => failed('The upload was interrupted. Try again.');
    xhr.onload = () => {
        if (xhr.status !== 200) return failed(xhr.responseText);
        say('Installed. Restarting, this page will reload.');
        const reload = () => fetch('/').then(() => location.replace('/'), () => setTimeout(reload, 2000));
        setTimeout(reload, 6000);
    };
    xhr.send(file);
};

// --- Dragging steps into order ---

document.onpointerdown = event => {
    const grip = event.target.closest('.grip');
    if (!grip) return;
    const row = grip.parentNode;
    const height = row.offsetHeight;
    let startY = event.clientY;
    grip.setPointerCapture(event.pointerId);
    row.classList.add('lift');
    grip.onpointermove = move => {
        let offset = move.clientY - startY;
        const next = offset > 0 ? row.nextElementSibling : row.previousElementSibling;
        if (next && Math.abs(offset) > height / 2) {
            // Move the neighbour, not the row: moving the row would drop the pointer
            if (offset > 0) row.before(next); else row.after(next);
            startY += offset > 0 ? height : -height;
            offset = move.clientY - startY;
        }
        row.style.transform = `translateY(${offset}px)`;
    };
    grip.onlostpointercapture = () => {
        draft.steps = [...row.parentNode.children].map(child => draft.steps[child.dataset.i]);
        row.classList.remove('lift');
        drawn = '';
        draw();
    };
};

document.onkeydown = event => {
    const change = {ArrowUp: -1, ArrowDown: 1}[event.key];
    const grip = event.target.closest('.grip');
    if (!grip || !change) return;
    event.preventDefault();
    const from = +grip.parentNode.dataset.i;
    const to = from + change;
    if (!draft.steps[to]) return;
    [draft.steps[from], draft.steps[to]] = [draft.steps[to], draft.steps[from]];
    draw();
    document.querySelectorAll('.grip')[to].focus();
};

// --- Pages ---

const header = (title, links) => `<nav>
    <span class="link ${conn}" role="status">${{ok: 'Connected', wait: 'Checking', lost: 'Disconnected'}[conn]}</span>
    ${links.map(([name, hash]) => `<a href="#${hash}">${name}</a>`).join('')}</nav><h1>${title}</h1>`;

const summary = steps => `${steps.map(step => ZONES[step.id]).join(', ') || 'No steps yet'}, ${total(steps)} min`;

const clockIcon = '<svg width="22" height="22" viewBox="0 0 24 24" fill="none" stroke="#fff" stroke-width="2.4" stroke-linecap="round" style="vertical-align:middle"><circle cx="12" cy="12" r="9"/><path d="M12 7v5l3 2"/></svg>';

// The panel at the top. A single timer only needs its card, so a queue shows from two.
function runPanel(run) {
    const {kind, step, steps, pending} = run;
    if (kind === 'queue' && steps.length < 2) return '';
    const state = i => i < step ? 'done' : i === step ? 'now' : '';
    return `<section class="run">
        <div class="row soft"><span>${kind === 'queue' ? 'Timer queue' : escapeHtml(run.name) + ' routine'}</span>
        <span>Step ${step + 1} of ${steps.length}</span></div>
        <div class="row big"><span>${ZONES[steps[step].id]}</span><span data-left="run"></span></div>
        <div class="pipe"><i></i>${steps.map((s, i) => `<b style="flex:${s.sec}" class="${state(i)}"></b>`).join('')}</div>
        ${steps.length < 6 ? `<div class="names">${steps.map((s, i) => `<span style="flex:${s.sec}" class="${state(i)}">${ZONES[s.id]}</span>`).join('')}</div>` : ''}
        ${pending.length ? `<div class="soft">Then ${pending.map(s => ZONES[s.id]).join(', ')}</div>` : ''}
        <div class="btns"><button data-do="skip" ${off()}>Skip step</button>
        <button class="r" data-do="stop" ${off()}>${kind === 'queue' ? 'Stop all' : 'Stop routine'}</button></div></section>`;
}

const off = (disabled = false) => disabled || conn !== 'ok' ? 'disabled' : '';

function zoneCard(name, id) {
    const run = status?.run;
    const on = status?.relays[id].rem > 0;
    const waiting = run && [...run.pending, ...(run.kind === 'queue' ? run.steps.slice(run.step + 1) : [])].find(s => s.id === id);
    return `<section class="card zone ${on ? 'on' : ''}"><div class="row"><span class="name">${name}</span>
        ${!status ? '<span class="soft">Checking</span>' : ''}
        ${waiting ? `<button class="queued" data-do="off:${id}" ${off()} aria-label="Remove ${name} from the queue">Queued, ${Math.ceil(waiting.sec / 60)} min ×</button>` : ''}
        ${on ? `<span class="pill" data-left="${id}"></span>` : ''}
        <button class="tm b" data-do="timer:${id}" ${off()} aria-label="Set a timer for ${name}">${clockIcon}</button></div>
        <div class="rock" role="group" aria-label="${name}"><div class="${flipped === id ? 'flip' : ''}">
        <button data-do="off:${id}" aria-pressed="${!on}" ${off()}>Off</button>
        <button data-do="on:${id}" aria-pressed="${on}" ${off()}>On</button></div></div></section>`;
}

const pages = {
    ''() {
        const run = status?.run;
        const seen = new Date(statusAt).toLocaleTimeString([], {hour: '2-digit', minute: '2-digit'});
        return header('Watering Control', [['Routines', 'routines'], ['Settings', 'settings']]) +
            (conn === 'lost' ? `<div class="warn"><b>Can’t reach the controller.</b> ${status ? `Showing its state from ${seen}. ` : ''}Trying again every few seconds.</div>` : '') +
            `<div class="${conn === 'lost' ? 'stale' : ''}">${run ? runPanel(run) : ''}${ZONES.map(zoneCard).join('')}
            <h2>Routines</h2>${(routines || []).map((routine, i) => run?.kind === 'routine' && run.index === i ? '' :
                `<div class="go row"><div><div class="name">${escapeHtml(routine.name)}</div><div class="soft">${summary(routine.steps)}</div></div>
                <button class="sm" data-do="start:${i}" ${off(run || !routine.steps.length)}>Start</button></div>`).join('') ||
                `<p class="soft">${routines ? 'No routines yet. Create one on the Routines page.' : 'Loading'}</p>`}</div>`;
    },

    routines: () => header('Routines', [['Dashboard', '']]) +
        (routines ? routines.map((routine, i) => `<div class="card row"><div><div class="name">${escapeHtml(routine.name)}</div>
            <div class="soft">${summary(routine.steps)}</div></div><button class="sm" data-do="edit:${i}">Edit</button></div>`).join('') +
            `<div class="btns"><button class="g" data-do="edit:${routines.length}">New routine</button></div>` : '<p class="soft">Loading</p>'),

    edit: () => header(routines[draft.index] ? 'Edit routine' : 'New routine', [['Dashboard', '']]) +
        `<label>Name<input id="name" maxlength="28" placeholder="For example, Morning"></label>
        <h2 class="row" style="margin-top:8px"><span>Steps</span><span class="soft">${total(draft.steps)} min in total</span></h2>
        ${draft.steps.length ? `<div class="card steps">${draft.steps.map(({id, duration}, i) => `<div class="step" data-i="${i}">
            <button class="grip" aria-label="Move ${ZONES[id]}. Drag, or use the arrow keys">☰</button><span class="name">${ZONES[id]}</span>
            <div class="dur"><button data-do="minutes:${i}:-1" aria-label="One minute less">−</button><output>${duration} min</output>
            <button data-do="minutes:${i}:1" aria-label="One minute more">+</button></div>
            <button class="x" data-do="removeStep:${i}" aria-label="Remove ${ZONES[id]}">×</button></div>`).join('')}</div>` :
            '<p class="soft" style="margin-bottom:14px">Add the first zone to water.</p>'}
        <div class="chips">${ZONES.map((name, id) => `<button data-do="addStep:${id}">+ ${name}</button>`).join('')}</div>
        <div class="btns" style="margin-top:28px"><button data-do="cancel">Cancel</button>
        <button class="g" data-do="save" ${off(!draft.steps.length)}>Save routine</button></div>
        ${routines[draft.index] ? `<div class="btns"><button class="${confirmDelete ? 'r' : 'quiet'}" data-do="remove" ${off()}>
            ${confirmDelete ? 'Tap again to delete' : 'Delete routine'}</button></div>` : ''}`,

    settings: () => header('Settings', [['Dashboard', '']]) +
        `<section class="card"><div class="name">Update the controller</div>
        <p class="soft">Choose a .bin file. Watering stops, and the controller restarts when it’s done. Your routines are kept.</p>
        <progress value="0" hidden></progress>
        <div class="btns"><button class="b" data-do="pick:0" ${off()}>Firmware</button><button class="b" data-do="pick:1" ${off()}>Web pages</button></div>
        <input id="file0" type="file" accept=".bin" hidden><input id="file1" type="file" accept=".bin" hidden></section>
        <section class="card"><div class="name">Signed in on this device</div>
        <p class="soft">You can also sign out every phone and computer at once.</p>
        <div class="btns"><button data-do="signOut:0" ${off()}>Sign out</button><button class="quiet" data-do="signOut:1" ${off()}>Sign out everywhere</button></div></section>`,

    login: () => `<form class="card" style="margin-top:12vh;padding:24px"><h1 style="margin-top:0">Watering Control</h1>
        ${signIn.setup ? '<p class="soft" style="margin-bottom:12px">Choose a password to protect the controller. Use at least 8 characters.</p>' : ''}
        <label>${signIn.setup ? 'New password' : 'Password'}<input name="password" type="password" required ${signIn.setup ? 'minlength="8" autocomplete="new-password"' : 'autocomplete="current-password"'}></label>
        <label><input name="remember" type="checkbox" checked> Keep me signed in</label>
        <div class="btns"><button class="g">${signIn.setup ? 'Save password' : 'Sign in'}</button></div></form>`
};
actions.cancel = () => location.hash = 'routines';

function draw() {
    if (uploading || $('.lift')) return; // Not in the middle of an upload or a drag
    let name = page();
    if (!pages[name] || name === 'edit' && !(draft && routines)) name = '';
    const html = pages[name]();
    // Redrawing only on real changes keeps focus, typing and animations intact
    if (html !== drawn) {
        const controls = () => [...app.querySelectorAll('button,a,input')];
        const focused = controls().indexOf(document.activeElement);
        app.innerHTML = drawn = html;
        if (name === 'edit') $('#name').value = draft.name;
        if (focused >= 0) controls()[focused]?.focus({preventScroll: true});
    }
    tick();
}

// Countdowns live outside the drawn HTML, so they can change every second
function tick() {
    if (!status) return;
    // While disconnected, the time shown is the last one we were told
    const now = sec => conn === 'ok' ? left(sec) : sec;
    const run = status.run;
    app.querySelectorAll('[data-left]').forEach(element => {
        const id = element.dataset.left;
        element.textContent = clock(now(id === 'run' ? run.rem : status.relays[id].rem));
    });
    const water = $('.pipe i');
    if (water) {
        const all = run.steps.reduce((sum, step) => sum + step.sec, 0);
        const done = run.steps.slice(0, run.step + 1).reduce((sum, step) => sum + step.sec, 0) - now(run.rem);
        water.style.width = done / all * 100 + '%';
    }
}

setInterval(() => {
    tick();
    // Something just ran out, so ask what's next
    if (conn === 'ok' && !document.hidden && status?.relays.some(r => r.rem && left(r.rem) === 0) && Date.now() - statusAt > 1500) poll();
}, 1000);

onhashchange = () => {
    if (page() !== 'edit') draft = null;
    draw();
    scrollTo(0, 0);
};
document.onvisibilitychange = () => document.hidden || poll();

draw();
poll(firstStatus);
