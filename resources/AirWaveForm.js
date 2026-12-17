// Called once per operation, only in the Stations top-level document.
// Authentication runs in the native client. This adapter never receives credentials.
(request, offline) => {
    "use strict";
    const state = (page, more = {}) => ({ page, ...more });
    const issues = new Set();
    const stop = reason =>
        state("manual", { reason, issues: [...issues], beforeSubmit: request.command === "submit" });
    if (
        window !== top ||
        (offline ? location.href !== "about:blank" : location.origin !== "https://airwave.coxhn.net")
    )
        return stop("site");
    const all = (selector, root = document) => Array.from(root.querySelectorAll(selector));
    const shown = el => !!el?.getClientRects().length && getComputedStyle(el).visibility !== "hidden";
    const single = list => (list.length === 1 ? list[0] : null);
    const text = el => (el?.innerText || el?.textContent || "").replace(/\s+/g, " ").trim();
    const name = el =>
        ((el.matches("input") ? el.value : text(el)) || el.getAttribute("aria-label") || el.title).trim();
    if (!document.body) return state("loading");
    // Sign-in controls can be created by scripts and need not belong to a
    // traditional POST form. Never fill them or invoke a page login handler.
    if (all("input[type=password]").some(shown)) {
        if (all('input[type=checkbox][required],input[autocomplete="one-time-code"]').some(shown))
            return stop("challenge");
        return state("login");
    }
    const links = all(
        "a,button,[role=button],[role=menuitem],input[type=submit],input[type=button]"
    ).filter(el => shown(el) && !el.disabled);
    const button = label => single(links.filter(el => name(el) === label));
    // Some AMP menus are rendered as clickable tree labels, without an anchor.
    const menu = label =>
        button(label) ||
        single(
            all("li,span,div").filter(
                el =>
                    el.childElementCount === 0 &&
                    shown(el) &&
                    text(el) === label &&
                    (el.onclick ||
                        getComputedStyle(el).cursor === "pointer" ||
                        el.closest("nav,[role=navigation]"))
            )
        );
    const words = document.body.innerText;
    const command = request.command;
    const applyButtons = () =>
        links.filter(
            el =>
                /^apply\s+changes(?:\s+now)?$/i.test(name(el)) &&
                !el.matches(":disabled") &&
                el.getAttribute("aria-disabled") !== "true"
        );
    const safeTarget = el => {
        const raw =
            el.getAttribute("formaction") || el.form?.getAttribute("action") || el.getAttribute("href");
        if (!raw || raw.startsWith("javascript:")) return true;
        const dest = new URL(raw, document.baseURI);
        return (
            dest.origin === location.origin &&
            !dest.username &&
            !dest.password &&
            !/definition|report_def|\/login\b/i.test(dest.pathname)
        );
    };
    const clickHere = el => {
        if (el.form) {
            el.form.target = "_self";
            el.setAttribute("formtarget", "_self");
        }
        if (el.matches("a")) el.target = "_self";
        el.click();
    };
    if (command === "checkDelete" || command === "applyDelete") {
        // A confirmation can be a redirected page or a delayed inline dialog.
        // Never approve an arbitrary queue of changes on the same server.
        const wanted = request.runs;
        if (
            offline ||
            !Array.isArray(wanted) ||
            !wanted.length ||
            wanted.some(run => !run.deletable || !run.id || !run.title)
        )
            return stop("deleteReview");
        const candidates = applyButtons();
        if (!candidates.length && command === "checkDelete") return state("awaitReview");
        const apply = single(candidates);
        if (!apply || !safeTarget(apply) || apply.dataset.acsApplied) return stop("deleteReview");
        const operator = words.match(/\bLog\s*out\s+(\S+)/i)?.[1];
        if (operator && wanted.some(run => run.operator !== operator)) return stop("deleteReview");
        // The Generated list already verified the exact checked IDs before Delete.
        // AMP can summarize the batch, repeat titles or put the summary outside the form.
        const dialog = apply.closest("[role=dialog],dialog,.modal,.ui-dialog");
        const scope = dialog || apply.closest("main,[role=main]") || document.body;
        const content = text(scope);
        const selected = new Map(wanted.map(run => [run.id, run]));
        const ids = new Set();
        if (
            /\/(?:login|report_def|definitions?)\b/i.test(location.pathname) ||
            /\b(?:configure|reboot|(?:add|delete|modify|remove|update|edit)\s+(?:the\s+)?(?:selected\s+)?(?:all\b|devices?|groups?|folders?|users?|report definitions?)|pending changes for (?:devices?|groups?|folders?))\b/i.test(
                content
            )
        )
            return stop("deleteReview");
        for (const match of content.matchAll(
            /\breport\s+(?:ids?\b\s*[:#]?\s*|#\s*)([a-f0-9-]+\b(?:\s*,\s*#?[a-f0-9-]+\b)*)/gi
        ))
            for (const id of match[1].split(/\s*,\s*#?/)) ids.add(id);
        for (const el of all("[data-report-id]", scope))
            if (shown(el) && !el.closest("tr")?.querySelector("input[type=checkbox]"))
                ids.add(el.dataset.reportId);
        for (const el of Array.from(apply.form?.elements || [])) {
            if (el.type === "hidden" && /^(?:generated_)?(?:report|run)_?ids?(?:\[\])?$/i.test(el.name))
                for (const id of el.value.split(/[,\s]+/).filter(Boolean)) ids.add(id);
        }
        // Reject explicit contradictions, without treating extra labels or
        // unlabeled numbers (dates, totals, numeric SSIDs) as run identifiers.
        for (const table of all("table", scope)) {
            if (!shown(table) || !table.rows.length || table.querySelector("input[type=checkbox]"))
                continue;
            const columns = Array.from(table.rows[0].cells, text);
            const index = columns.findIndex(s => /^(?:report )?id$/i.test(s));
            if (index < 0) continue;
            const title = columns.findIndex(s => /^(?:report )?(?:title|name)$/i.test(s));
            for (const row of Array.from(table.rows).slice(1)) {
                if (!shown(row) || !row.cells[index] || row.cells[index].colSpan > 1) continue;
                const id = text(row.cells[index]).replace(/^#\s*/, "");
                if (!/^[a-f0-9-]+$/i.test(id)) continue;
                ids.add(id);
                const label = row.cells[title] && text(row.cells[title]);
                if (label && selected.has(id) && label !== selected.get(id).title)
                    return stop("deleteConflict");
            }
        }
        if ([...ids].some(id => !selected.has(id))) return stop("deleteConflict");
        const reportAction =
            /\b(?:delet(?:e|ing|ion)|remov(?:e|ing|al))\s+(?:of\s+)?(?:the\s+)?(?:(?:following|selected|these|\d+)\s+)?(?:generated\s+)?reports?\b|\breports?\s+(?:to be deleted|deletion)\b/i.test(
                content
            );
        const summary =
            wanted.some(run => content.includes(run.title)) ||
            content.split(/[\s,:#]+/).some(part => selected.has(part));
        if (
            !reportAction &&
            !ids.size &&
            !summary &&
            !(
                location.pathname === "/reports_list" &&
                /\b(?:confirm changes|delete|remove)\b/i.test(content)
            )
        )
            return stop("deleteReview");
        if (command === "checkDelete") return state("applyReady");
        apply.dataset.acsApplied = "1";
        clickHere(apply);
        return state("applySent");
    }
    const watching = command === "watch" || command === "refresh" || command === "export";
    // Some report skins link both the PDF icon and its adjacent text.
    // Only collapse duplicates when they identify the same destination.
    const exports = links.filter(el => /^PDF export$/i.test(name(el)));
    const pdf =
        single(exports) ||
        (exports.length &&
        exports[0].href &&
        exports.every(el => el.href === exports[0].href && !el.onclick)
            ? exports[0]
            : null);
    const normalize = s => (s || "").replace(/\s+/g, " ").trim();
    const dates = s =>
        Array.from(
            s.matchAll(
                /\b(\d{1,2})\/(\d{1,2})\/(\d{4})[,\s]+(\d{1,2}):(\d\d)(?::\d\d)?\s*(AM|PM)?\s*\(?(PST|PDT)?/gi
            ),
            ([, m, d, y, h, min, period, zone]) => {
                const hour = period ? (+h % 12) + (period.toUpperCase() === "PM" ? 12 : 0) : +h;
                const day = [m, d, y].map(n => n.padStart(2, "0")).join("/");
                const wall = day + " " + String(hour).padStart(2, "0") + ":" + min;
                const utc = zone
                    ? Date.UTC(+y, +m - 1, +d, hour + (zone.toUpperCase() === "PST" ? 8 : 7), +min)
                    : 0;
                return { wall, utc, order: utc || Date.UTC(+y, +m - 1, +d, hour, +min) };
            }
        );
    const recent = stamp =>
        stamp && stamp.utc && stamp.utc >= request.since && stamp.utc <= Date.now() + 60000;
    const interval = stamps =>
        stamps.length >= 2 && stamps[0].wall === request.start && stamps[1].wall === request.end;
    // Some date controls reformat the entered 24-hour time on blur. Accept
    // only a complete, unambiguous representation of the requested midnight.
    const sameMidnight = (value, expected) => {
        const match = normalize(value).match(/^(\d{1,2})\/(\d{1,2})\/(\d{4}) (?:0{1,2}:00|12:00 ?AM)$/i);
        return (
            !!match &&
            match[1].padStart(2, "0") + "/" + match[2].padStart(2, "0") + "/" + match[3] + " 00:00" ===
                expected
        );
    };
    // ExecuteScript does not await a fetch promise. Keep the bytes inside
    // this document, and let Qt approve the exact object URL before saving.
    const transfer = Symbol.for("acs.airwave.pdf");
    if (command === "pdfStatus" || command === "saveExport") {
        const job = window[transfer];
        if (!job || job.failed) return stop(job?.failed || "pdfLost");
        if (!job.url) return state("fetching");
        if (command === "pdfStatus") return state("pdfReady", { url: job.url });
        if (job.url !== request.blob || job.sent) return stop("pdfLost");
        job.sent = true;
        const a = document.createElement("a");
        a.href = job.url;
        a.download = "AirWave.pdf";
        document.body.append(a);
        a.click();
        a.remove();
        return state("exporting");
    }
    if (watching && request.completed && /Generated\s+on\s*:?\s*\d{1,2}\//i.test(words) && !pdf)
        return stop("pdfLink");
    if (pdf && /Generated\s+on/i.test(words)) {
        if (!watching) return state("detail");
        const parts = normalize(words).split(/Generated on\s*:?\s*(?=\d{1,2}\/\d{1,2}\/\d{4})/i);
        const title = normalize(request.title);
        const matchesTitle = s => s === title || s.startsWith(title + " for ");
        const headings = all("h1,h2,h3,h4,[role=heading]").filter(shown);
        const titled =
            headings.some(el => matchesTitle(text(el))) ||
            words.split(/\r?\n/).some(line => matchesTitle(normalize(line)));
        const completed = parts.length === 2 && dates(parts[1])[0];
        const sameRun = request.completed
            ? completed &&
              completed.wall === request.completed.wall &&
              (!request.completed.utc || !completed.utc || completed.utc === request.completed.utc)
            : recent(completed);
        if (request.browsed && location.href !== request.href) return stop("detailLink");
        if (!title || !titled) return stop("detailTitle");
        if (!sameRun) return stop("detailTime");
        if ((!request.browsed || (request.start && request.end)) && !interval(dates(parts[0]).slice(-2)))
            return stop("detailDates");
        if (command !== "export") return state("matched");
        // Retrieve a normal same-site export link once with the current
        // session. Inline and attachment responses follow the same path.
        if (pdf.matches("a[href]") && !offline && !pdf.href.startsWith("javascript:")) {
            const url = new URL(pdf.href);
            if (url.origin !== location.origin || url.username || url.password) return stop("site");
            if (!pdf.onclick && url.pathname + url.search !== location.pathname + location.search) {
                if (window[transfer]) return stop("pdfLost");
                const job = (window[transfer] = {});
                fetch(url.href, {
                    method: "GET",
                    mode: "same-origin",
                    credentials: "same-origin",
                    cache: "no-store"
                })
                    .then(async response => {
                        if (response.status === 401 || response.status === 403)
                            return (job.failed = "session");
                        if (!response.ok) return (job.failed = "pdfHttp");
                        if (new URL(response.url).origin !== location.origin) return (job.failed = "site");
                        const data = await response.blob();
                        if (
                            (await data.slice(0, 5).text()) !== "%PDF-" ||
                            !(await data.slice(-2048).text()).includes("%%EOF")
                        )
                            return (job.failed = "pdfInvalid");
                        job.url = URL.createObjectURL(data.slice(0, data.size, "application/pdf"));
                    })
                    .catch(() => {
                        job.failed = "pdfFetch";
                    });
                return state("fetching");
            }
            pdf.removeAttribute("target");
            pdf.download = "AirWave.pdf";
        }
        pdf.click();
        return state("exporting");
    }
    if (command === "export") return stop("different");
    const preparing = command === "prepare";
    const onList = location.pathname === "/reports_list";
    const generated =
        (onList || /Generated reports\b/i.test(words)) && /Generat(?:ion|ed)\s+Time/i.test(words);
    const definitionsPage = /Report definitions\s*:/i.test(words) && /New Report Definition/i.test(words);
    const form = button("Add and Run") && /Report Definition/i.test(words);
    const reportId = row => {
        const box = single(all("input[type=checkbox][value]", row));
        const id =
            row.getAttribute("data-report-id") ||
            box?.getAttribute("data-report-id") ||
            box?.getAttribute("value");
        return id && /^(?:[1-9]\d{0,18}|[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12})$/i.test(id) ? id : "";
    };
    function reportTable(required) {
        const heading = c =>
            normalize(
                text(c)
                    .toLowerCase()
                    .replace(/[▼▲▴▾↑↓↕]/g, " ")
            )
                .replace(/^generated time$/, "generation time")
                .replace(/^title search$/, "title");
        const candidates = [];
        for (const row of all("tr")) {
            if (row.cells.length < required.length || !shown(row)) continue;
            const cols = Array.from(row.cells, heading);
            if (required.every(k => cols.includes(k) && cols.indexOf(k) === cols.lastIndexOf(k)))
                candidates.push({ row, cols });
        }
        const header = single(candidates);
        if (!header) return null;
        return {
            cell: (row, key) => row.cells[header.cols.indexOf(key)],
            rows: Array.from(header.row.closest("table").rows).filter(r => r !== header.row && shown(r))
        };
    }
    // Browse only the Generated page in this signed-in session. Keep navigation
    // bound to AirWave's own pager and the exact title links, never guessed IDs.
    if (command === "catalog" || command === "nextPage" || command === "deleteRuns") {
        if (!onList && !offline) return stop("list");
        const info = normalize(words);
        const range = info.match(/([\d,]+)\s*[-–]\s*([\d,]+)\s+of\s+([\d,]+)\s+Reports\b/i);
        const pages = info.match(/\bPage\s+(\d+)\s+of\s+(\d+)/i);
        const total = range ? Number(range[3].replace(/,/g, "")) : 0;
        const current = pages ? Number(pages[1]) : 0;
        const table = reportTable(["generation time", "title"]);
        if (!table)
            return /\b0 Reports\b|No (?:generated )?reports (?:found|available)/i.test(info)
                ? state("catalog", { rows: [], total: 0 })
                : stop("columns");
        const entries = [],
            boxes = [];
        const operator = info.match(/\bLog\s*out\s+(\S+)/i)?.[1];
        for (const row of table.rows) {
            const read = key => text(table.cell(row, key));
            const title = read("title"),
                time = read("generation time");
            if (!title || !time) continue;
            const pending = /^(pending|running|queued|processing)/i.test(time);
            const completed = dates(time)[0];
            const links = all("a[href]", table.cell(row, "title")).filter(
                a => shown(a) && text(a) === title && a.getAttribute("aria-disabled") !== "true"
            );
            const link = single(links);
            const url = link && new URL(link.href, location.href);
            const usable =
                url &&
                !pending &&
                completed &&
                url.origin === location.origin &&
                !url.username &&
                !url.password &&
                url.pathname !== location.pathname;
            const from = read("report start"),
                to = read("report end");
            const box = single(all("input[type=checkbox]", row)),
                id = reportId(row);
            const deletable = !!(
                usable &&
                operator &&
                read("user") &&
                id &&
                box &&
                shown(box) &&
                !box.matches(":disabled") &&
                box.getAttribute("aria-disabled") !== "true"
            );
            boxes.push(box);
            entries.push({
                title,
                time,
                id,
                deletable,
                operator,
                subject: read("subject"),
                owner: read("user"),
                type: read("type"),
                from,
                to,
                start: dates(from)[0]?.wall,
                end: dates(to)[0]?.wall,
                completed,
                pending,
                href: usable ? url.href : ""
            });
        }
        if (command === "deleteRuns") {
            // Only click AirWave's own Generated-list control. Never infer
            // a deletion URL or use a row's display name as an identifier.
            const wanted = request.runs;
            if (
                !onList ||
                offline ||
                !generated ||
                definitionsPage ||
                form ||
                !Array.isArray(wanted) ||
                !wanted.length ||
                !operator ||
                applyButtons().length ||
                !/Generated reports\s*:/i.test(words)
            )
                return stop("selection");
            const selected = new Set();
            for (const run of wanted) {
                const live = single(entries.filter(e => e.id === run.id));
                if (
                    !live?.deletable ||
                    !run.deletable ||
                    ["title", "owner", "operator", "time", "from", "to", "subject", "type", "href"].some(
                        k => live[k] !== run[k]
                    )
                )
                    return stop("selection");
                selected.add(boxes[entries.indexOf(live)]);
            }
            const checked = () => all("input[type=checkbox]:checked");
            if (selected.size !== wanted.length || checked().length) return stop("selection");
            for (const box of selected) {
                if (!box.isConnected || box.checked || box.indeterminate) return stop("selection");
                box.click();
            }
            const actual = checked();
            if (
                actual.length !== selected.size ||
                actual.some(
                    box =>
                        !selected.has(box) ||
                        box.indeterminate ||
                        box.matches(":disabled") ||
                        !shown(box) ||
                        reportId(box.closest("tr")) !== entries[boxes.indexOf(box)].id
                )
            )
                return stop("selection");
            const action = single(
                all("button,input[type=submit],input[type=button],a,[role=button]").filter(
                    el =>
                        shown(el) &&
                        !el.matches(":disabled") &&
                        el.getAttribute("aria-disabled") !== "true" &&
                        /^delete(?: selected)?(?: (?:generated )?reports?)?$/i.test(name(el)) &&
                        !table.rows.includes(el.closest("tr"))
                )
            );
            if (!action || action.dataset.acsDeleted || !safeTarget(action)) return stop("deleteControl");
            if (action.form && actual.some(box => box.form !== action.form)) return stop("deleteControl");
            action.dataset.acsDeleted = "1";
            clickHere(action);
            return state("deleteSent");
        }
        if (!entries.length && (total || !/\b0 Reports\b|No (?:generated )?reports/i.test(info)))
            return state("loading");
        const more = pages
            ? current < Number(pages[2])
            : range && Number(range[2].replace(/,/g, "")) < total;
        if (command === "nextPage") {
            if (!more) return stop("pager");
            const pager = all(
                "a,button,input[type=button],[role=button],span[onclick],img[onclick]"
            ).filter(el => {
                if (
                    !shown(el) ||
                    el.matches(":disabled") ||
                    el.getAttribute("aria-disabled") === "true" ||
                    table.rows.includes(el.closest("tr"))
                )
                    return false;
                const label = normalize(name(el) || el.getAttribute("alt") || el.querySelector("img")?.alt);
                if (!/^(?:>|›|→|next(?: page)?)$/i.test(label) && !el.matches('[rel="next"]')) return false;
                if (el.href && !el.href.startsWith("javascript:")) {
                    const url = new URL(el.href, location.href);
                    if (url.origin !== location.origin || url.pathname !== "/reports_list") return false;
                } else if (
                    !/Page\s+\d+\s+of|of\s+[\d,]+\s+Reports/i.test(
                        normalize(el.parentElement?.parentElement?.innerText)
                    )
                )
                    return false;
                return !el.matches("button:not([type=button])") || !el.form;
            });
            const next = pager[0];
            if (!next) return stop("pager");
            next.click();
            return state("turning");
        }
        return state("catalog", { rows: entries, total, current, more: !!more });
    }
    // Correlate a pending row by its server ID when available. Otherwise
    // require a fresh timestamp, unless the operator asked for an existing run.
    if (watching) {
        if (request.browsed) return stop("pdfLink");
        if (!request.title || !request.start || !request.end || !request.since || !request.ssids?.length)
            return stop("different");
        let progress = "searching",
            pendingId = request.pendingId;
        if (generated) {
            // AMP lets users reorder columns. Ignore sort indicators, and
            // require one unambiguous visible table with every matching key.
            const keys = [
                "generation time",
                "title",
                "type",
                "subject",
                "user",
                "report start",
                "report end"
            ];
            const header = reportTable(keys);
            if (!header) return stop("columns");
            const { cell, rows: tableRows } = header;
            const operator = normalize(words).match(/\bLog\s*out\s+(\S+)/i)?.[1];
            if (!operator) return stop("operator");
            const rows = tableRows
                .filter(row => {
                    if (
                        !shown(row) ||
                        text(cell(row, "title")) !== normalize(request.title) ||
                        !/^custom$/i.test(text(cell(row, "type")))
                    )
                        return false;
                    const owner = text(cell(row, "user"));
                    if (owner !== operator) return false;
                    const subject = text(cell(row, "subject")).replace(/^(SSIDs?)\s*:\s*/i, "$1 ");
                    if (
                        request.ssids.length === 1
                            ? subject !== "SSID " + normalize(request.ssids[0])
                            : !/^\(Multiple(?:\.{3}|…)?\)$/i.test(subject) &&
                              subject !== "SSIDs " + normalize(request.title) &&
                              subject !== "SSID " + normalize(request.title)
                    )
                        return false;
                    return interval(
                        dates(text(cell(row, "report start")) + " " + text(cell(row, "report end")))
                    );
                })
                .map(row => {
                    const value = text(cell(row, "generation time"));
                    return {
                        row,
                        id: reportId(row),
                        stamp: dates(value)[0],
                        pending: /^(pending|running|queued|processing)/i.test(value)
                    };
                });
            const pending = rows.filter(r => r.pending);
            if (!pendingId && pending.length > 1) return stop("different");
            if (!pendingId && pending.length === 1) {
                const id = pending[0].id;
                if (id && tableRows.filter(row => reportId(row) === id).length === 1) pendingId = id;
            }
            let ready = rows.filter(r => !r.pending && r.stamp);
            if (pendingId) {
                ready = ready.filter(r => r.id === pendingId);
                if (rows.filter(r => r.id === pendingId).length > 1) return stop("different");
            } else if (pending.length) ready = [];
            else if (request.existing) {
                const latest = Math.max(...ready.map(r => r.stamp.order));
                ready = ready.filter(r => r.stamp.order === latest);
            } else ready = ready.filter(r => recent(r.stamp));
            if (ready.length > 1) return stop("different");
            if (ready.length === 1) {
                const { row, stamp } = ready[0];
                const link = single(
                    all("a,button[type=button],[role=link]", cell(row, "title")).filter(
                        a =>
                            shown(a) &&
                            text(a) === normalize(request.title) &&
                            a.getAttribute("aria-disabled") !== "true" &&
                            !a.matches(":disabled")
                    )
                );
                const canOpen = link?.href
                    ? offline || new URL(link.href).origin === location.origin
                    : link && (link.onclick || link.matches("button[type=button],[role=link]"));
                if (canOpen) {
                    // Return the exact generation minute to Qt before clicking.
                    // Navigation may invalidate the script completion callback.
                    if (!request.completed) return state("ready", { completed: stamp, pendingId });
                    if (request.completed.order !== stamp.order) return stop("different");
                    if (link.dataset.acsOpened) return stop("detailLink");
                    link.dataset.acsOpened = "true";
                    link.removeAttribute("target");
                    link.click();
                    return state("opening");
                }
                progress = "link";
            } else if (pending.some(r => !pendingId || r.id === pendingId)) progress = "pending";
            else if (rows.length) progress = "time";
            else progress = "missing";
            if (pendingId && !request.pendingId) {
                return state("waiting", { progress, pendingId });
            }
        }
        if (form && command === "refresh") return stop("unsure");
        if (command === "refresh" && !request.completed) {
            // The gateway can land on a page with no Reports menu. Do not
            // keep inspecting that page or reload a submitted form.
            if (!offline) return state("reloadList");
            const list = button("Generated") || button("Generated Reports");
            if (list) list.click();
        }
        return state("waiting", { progress });
    }
    if ((command === "fill" || command === "submit") && !form) return stop("changed");
    const follow = (el, step) => {
        if (!el) return stop("navigation");
        if (request.previous === step) return state("advance", { step });
        el.click();
        return state("advance", { step });
    };
    if (generated && !preparing) {
        const row =
            request.title &&
            single(all("tr").filter(r => all("td", r).some(cell => text(cell) === request.title)));
        return state(row && /\bPending\b/i.test(text(row)) ? "pending" : "generated");
    }
    if (definitionsPage) {
        return preparing
            ? follow(button("Add") || button("New Report Definition"), "add")
            : state("definitions");
    }
    if (!form) {
        const reports = menu("Reports");
        const definitions = menu("Definitions") || menu("Report Definitions");
        if (!reports && !definitions) return state("loading");
        if (!preparing) return state("home");
        if (definitions && /Reports/i.test(words)) return follow(definitions, "definitions");
        return follow(reports, "reports");
    }
    if (command === "inspect") return state("form");

    // Match a label and its own controls, never a field by its screen position.
    const clean = s => s.replace(/:$/, "").trim();
    const labels = all("td,th,label,legend,span,div,dt,b,strong").filter(
        el => el.childElementCount < 4 && el.textContent.length < 100 && shown(el)
    );
    function field(pattern, selector) {
        for (const label of labels.filter(el => pattern.test(clean(text(el))))) {
            if (label.control?.matches(selector)) return label.control;
            for (let row = label; row && row !== document.body; row = row.parentElement) {
                const items = all(selector, row).filter(shown);
                if (items.length) return single(items);
                if (row.matches("tr,fieldset,form")) break;
            }
        }
        return null;
    }
    const input = "input:not([type]),input[type=text],input[type=search]";
    const title = field(/^Title$/, input);
    const type = field(/^Type$/, "select");
    if (!title || !type || text(type.selectedOptions[0]) !== "Custom" || !words.includes("Custom Options"))
        return stop("custom");
    const action = button("Add and Run");
    if (
        title.form &&
        (title.form !== (action.form || action.closest("form")) ||
            new URL(action.getAttribute("formaction") || title.form.action || location.href, location.href)
                .origin !== location.origin)
    )
        return stop("custom");
    if ((preparing || command === "fill") && title.value.trim()) return stop("existing");

    // AMP 8.2.15.2 provides two columns. Locate each by heading, including
    // tables with a separate thead/tbody and divs with a pair of headers.
    const before = (a, b) => !!(a.compareDocumentPosition(b) & Node.DOCUMENT_POSITION_FOLLOWING);
    const elements = all(
        "th,td,div,span,b,strong,label,legend,p,h1,h2,h3,h4,h5,h6,li,a,button,font,em,[role=treeitem]"
    );
    const labelNode = (el, name) =>
        Array.from(el.childNodes).find(
            n => n.nodeType === Node.TEXT_NODE && clean(normalize(n.nodeValue)) === name
        );
    function labelBounds(el, name) {
        const node = labelNode(el, name);
        if (!node) return el.getBoundingClientRect();
        const range = document.createRange();
        range.selectNodeContents(node);
        return range.getBoundingClientRect();
    }
    function named(name, root = document) {
        const matches = elements.filter(
            el =>
                root.contains(el) &&
                shown(el) &&
                (labelNode(el, name) || (el.textContent.length < 300 && clean(text(el)) === name))
        );
        return matches.filter(el => !matches.some(child => child !== el && el.contains(child)));
    }
    const availableHead = single(named("Available Options"));
    const selectedHead = single(named("Selected Options"));
    if (!availableHead || !selectedHead) return stop("widgetHeadings");
    const restrictions = named("Report Restrictions").find(el => before(selectedHead, el));
    const customArea = el =>
        shown(el) &&
        !el.contains(selectedHead) &&
        !el.contains(availableHead) &&
        (!restrictions || (before(el, restrictions) && !el.contains(restrictions))) &&
        !el.querySelector("form,input[type=submit]");
    function column(head, caption) {
        const cell = head.closest("td,th");
        const row = cell?.parentElement;
        const next = cell?.closest("table")?.rows?.[row?.rowIndex + 1]?.cells?.[cell?.cellIndex];
        if (
            cell &&
            row.contains(availableHead) &&
            row.contains(selectedHead) &&
            !cell.contains(head === availableHead ? selectedHead : availableHead) &&
            next &&
            customArea(next) &&
            next.clientHeight >= 60
        )
            return next;
        const r = labelBounds(head, caption),
            x = r.left + r.width / 2;
        const candidates = all("div,td,table,ul,ol,section,[role=list],[role=tree]").filter(el => {
            if (!before(head, el) || !customArea(el)) return false;
            const b = el.getBoundingClientRect();
            return (
                b.top >= r.bottom - 5 &&
                b.top < r.bottom + 90 &&
                b.height >= 60 &&
                b.left <= x &&
                b.right >= x &&
                b.width >= 80
            );
        });
        // Prefer the outer pane so extra selected widgets cannot be hidden
        // by mistakenly reading only the first item inside it.
        return candidates.find(el => !candidates.some(other => other !== el && other.contains(el))) || null;
    }
    const available = column(availableHead, "Available Options"),
        box = column(selectedHead, "Selected Options");
    if (!available || !box || box.contains(available) || available.contains(box))
        return stop("widgetPanes");
    const widgets = ["Client Count", "Usage by SSID"];
    const selected = new Set();
    // Read the whole selected column. Reject other categories and repeats,
    // even if the two wanted names also appear there.
    const summary = normalize(box.innerText)
        .replace(/\s*[:：]\s*/g, ":")
        .replace(/[×↕]/g, "");
    const extra = summary
        .replace(/Network Usage:(Client Count|Usage by SSID)/g, (full, widget) => {
            if (selected.has(widget)) return full;
            selected.add(widget);
            return "";
        })
        .trim();
    if (extra) return stop("widgetContents");
    const missing = widgets.filter(widget => !selected.has(widget));
    if (missing.length && !preparing) return stop("widgetChanged");
    if (missing.length) {
        const network = single(named("Network Usage", available));
        if (!network) return stop("widgetCategory");
        const widget = missing[0];
        const group = network.closest("li,[role=treeitem]");
        const tree = group?.querySelector("ul,ol,[role=group]") || available;
        const items = named(widget, tree).filter(el => before(network, el));
        if (items.length > 1) return stop("widgetDuplicate");
        if (!items.length) {
            if (request.previous !== "expand" && !widgets.some(w => named(w, tree).length)) {
                // Legacy AMP can put the expander in a different cell from the label.
                const branch = network.closest("tr,li,[role=treeitem]") || network.parentElement;
                const rect = labelBounds(network, "Network Usage");
                const icons = all(
                    "img,button,[aria-expanded=false],[role=button],.hitarea,.tree-hit,.dynatree-expander,.jstree-ocl",
                    branch
                ).filter(el => {
                    const r = el.getBoundingClientRect();
                    return (
                        shown(el) &&
                        r.right <= rect.left + 4 &&
                        r.bottom > rect.top &&
                        r.top < rect.bottom &&
                        !(el.matches("button") && el.type === "submit")
                    );
                });
                const toggle =
                    icons.find(
                        el =>
                            el.getAttribute("aria-expanded") === "false" ||
                            /plus|expand|open|hitarea|ocl|\+/i.test(
                                [el.alt, el.title, el.className, el.getAttribute("src"), text(el)].join(" ")
                            )
                    ) ||
                    icons.at(-1) ||
                    network.closest("[aria-expanded=false]") ||
                    network;
                if (!toggle.closest("input,button[type=submit]")) return follow(toggle, "expand");
            }
            return stop(widget === widgets[0] ? "widgetClients" : "widgetUsage");
        }
        const item = items[0];
        if (item.closest("input,button[type=submit],a[href^='http']")) return stop("widgetTarget");
        const stage = request.previous;
        const dropped = "drop:" + widget,
            moved = "move:" + widget;
        if (stage === moved) return stop(widget === widgets[0] ? "dropClients" : "dropUsage");
        item.scrollIntoView({ block: "center", inline: "nearest", behavior: "instant" });
        const center = el => {
            const r = el === item ? labelBounds(item, widget) : el.getBoundingClientRect();
            return { clientX: r.left + r.width / 2, clientY: r.top + r.height / 2 };
        };
        const from = center(item);
        if (stage !== widget && stage !== dropped) {
            // AirWave supports double-click to add. Check the result on a
            // subsequent pass before attempting any drag or the next item.
            item.dispatchEvent(
                new MouseEvent("dblclick", {
                    ...from,
                    detail: 2,
                    bubbles: true,
                    cancelable: true,
                    view: window
                })
            );
            return state("advance", { step: widget });
        }
        const target =
            all("ul,ol,div,[role=list],table", box).find(
                el => shown(el) && el.clientHeight >= 60 && el.clientWidth >= 80
            ) || box;
        const to = center(target);
        if (stage === widget && item.closest("[draggable=true]")) {
            const dataTransfer = new DataTransfer();
            const send = (el, event, pos) =>
                el.dispatchEvent(
                    new DragEvent(event, {
                        ...pos,
                        bubbles: true,
                        cancelable: true,
                        view: window,
                        dataTransfer
                    })
                );
            send(item, "dragstart", from);
            send(target, "dragenter", to);
            send(target, "dragover", to);
            send(target, "drop", to);
            send(item, "dragend", to);
            return state("advance", { step: dropped });
        }
        // Mouse-driven trees need a real press, several moves and release.
        // Only return coordinates after a hit test inside both verified panes.
        const hit = pos => document.elementFromPoint(pos.clientX, pos.clientY);
        const source = hit(from),
            destination = hit(to);
        if (
            !source ||
            !destination ||
            !item.contains(source) ||
            !box.contains(destination) ||
            destination.closest("a,input,button,select,textarea") ||
            to.clientX <= from.clientX
        )
            return stop("widgetTarget");
        return state("drag", {
            step: moved,
            x: from.clientX,
            y: from.clientY,
            tx: to.clientX,
            ty: to.clientY
        });
    }
    const ssidLabel = /^(?:Filter by |Limit to |Restrict to )?SSIDs?(?: Filter| Restriction)?$/i;
    const selectedChoice = value =>
        /^(?:use )?selected(?: ssids?)?$/i.test(clean(normalize(value)).replace(/^[- ]+|[- ]+$/g, ""));
    const caption = el => {
        const label = el.labels?.[0];
        if (label?.textContent.trim()) return label.textContent.trim();
        if (el.nextSibling?.nodeType === Node.TEXT_NODE && el.nextSibling.textContent.trim())
            return el.nextSibling.textContent.trim();
        const aria = el.getAttribute("aria-label")?.trim();
        if (aria) return aria;
        const id = el.getAttribute("aria-labelledby");
        if (id) return document.getElementById(id)?.textContent.trim() || "";
        const sibling = el.nextElementSibling;
        if (
            sibling?.matches("span,label,b,strong") &&
            !sibling.querySelector("input,select,button") &&
            !sibling.control &&
            !sibling.htmlFor
        )
            return sibling.textContent.trim();
        // Older table layouts put the checkbox or radio and caption in separate cells.
        const cell = el.closest("td,th"),
            next = cell?.nextElementSibling;
        if (
            cell &&
            next &&
            !cell.textContent.trim() &&
            all("input", cell).length === 1 &&
            !next.querySelector("input,select,button")
        )
            return next.textContent.trim();
        return "";
    };
    const notify = el => {
        for (const event of ["input", "change"]) el.dispatchEvent(new Event(event, { bubbles: true }));
    };
    // Inspect independent fields together, even when the checklist fails.
    // Send only fixed issue keys to the status line. Recheck after edits.
    const start = field(/^Report Start$/i, input),
        end = field(/^Report End$/i, input);
    for (const [key, el] of [
        ["title", title],
        ["start", start],
        ["end", end]
    ]) {
        if (
            !el ||
            !shown(el) ||
            el.readOnly ||
            el.matches(":disabled") ||
            el.form !== title.form ||
            (command === "submit" &&
                (key === "title" ? el.value !== request.title : !sameMidnight(el.value, request[key])))
        )
            issues.add(key);
    }
    if (start === end || start === title || end === title) {
        issues.add("start");
        issues.add("end");
    }
    const dateIssue = issues.size > 0;
    for (const [key, label] of [
        ["schedule", "Schedule"],
        ["email", "Email Report"],
        ["export", "Export Report"]
    ]) {
        const el = field(new RegExp("^" + label + "$", "i"), "input[type=radio]:checked,select");
        const value = el?.matches("select")
            ? text(single(Array.from(el.selectedOptions)))
            : el && caption(el);
        if (!el || !shown(el) || el.form !== title.form || !/^no$/i.test(normalize(value))) issues.add(key);
    }
    // AMP places SSID: Use selected SSIDs under Report Restrictions.
    // Keep report columns and other "Selected" restrictions out of this match.
    if (!restrictions) return stop("filterSection");
    const usage = elements.find(
        el =>
            before(restrictions, el) &&
            el.textContent.length < 100 &&
            /^Usage by SSID\s*:?$/i.test(text(el)) &&
            shown(el) &&
            !el.closest("label")?.control?.matches("input[type=checkbox]") &&
            !el.querySelector("input") &&
            !el.previousElementSibling?.matches("input[type=checkbox]")
    );
    const inSection = el => before(restrictions, el) && (!usage || before(el, usage)) && shown(el);
    const headings = labels.filter(el => inSection(el) && ssidLabel.test(clean(text(el))));
    const controls = all("select,input[type=radio]").filter(inSection);
    const associated = el =>
        headings.some(label => {
            if (label.control) return label.control === el;
            const row = label.closest("tr,fieldset") || label.parentElement;
            return !row.matches("form,body") && row.contains(el) && before(label, el);
        });
    const choices = [];
    for (const el of controls) {
        const radio = el.matches("input");
        const options = radio ? [el] : Array.from(el.options);
        for (const option of options) {
            const wording = radio ? caption(el) : text(option);
            if (!selectedChoice(wording)) continue;
            if (
                associated(el) ||
                /(?:^|[^a-z])ssids?(?:[^a-z]|$)/i.test(el.name + " " + el.id) ||
                /\bssids?\b/i.test(wording)
            )
                choices.push({ el, option, radio });
        }
    }
    if (!choices.length) return stop("filterOption");
    if (choices.length !== 1) return stop("filterAmbiguous");
    const { el: filter, option, radio } = choices[0];
    if (
        filter.form !== title.form ||
        filter.matches(":disabled") ||
        option.matches(":disabled") ||
        filter.multiple
    )
        return stop("filterDisabled");
    if (!(radio ? filter.checked : option.selected)) {
        if (!preparing || request.previous === "filter") return stop("filterChanged");
        if (radio) return follow(filter, "filter");
        option.selected = true;
        notify(filter);
        return state("advance", { step: "filter" });
    }

    if (!usage) return stop("ssidBoundary");
    // The first control can toggle the entire checklist. Never offer it as a
    // network or click it, even when clearing an existing selection.
    const bulkLabel = s => /^(?:select all(?: ssids?)?|all ssids?)$/i.test(clean(normalize(s)));
    let bulk = null;
    const boxes = [],
        ssids = [],
        hiddenChecked = [];
    for (const el of all("input[type=checkbox]")) {
        if (!before(filter, el) || !before(el, usage)) continue;
        if (!shown(el) && !Array.from(el.labels || []).some(shown)) {
            if (el.checked && !el.matches(":disabled") && el.form === title.form) hiddenChecked.push(el);
            continue;
        }
        if (el.form !== title.form) issues.add("ssidScope");
        const name = caption(el);
        if (!name) {
            issues.add("ssidCaption");
            continue;
        }
        if (bulkLabel(name)) {
            if (bulk || boxes.length) issues.add("ssidBulk");
            bulk = el;
            continue;
        }
        if (el.matches(":disabled")) issues.add("ssidDisabled");
        boxes.push(el);
        ssids.push(name);
    }
    // Hidden widget settings can sit on either side of the SSID checklist.
    // Resolve the checklist again on each pass, including just before submit.
    // Never change a hidden setting. Treat matching form keys as part of the
    // selection even when a checked input was moved outside the list.
    if (hiddenChecked.length && boxes.length) {
        const first = boxes.length === 1 && bulk ? bulk : boxes[0];
        let list = first.parentElement;
        while (list && !list.contains(boxes[boxes.length - 1])) list = list.parentElement;
        const separateList =
            (boxes.length > 1 || bulk) && list && !list.contains(filter) && !list.contains(usage);
        const key = el => el.name.toLowerCase().replace(/(?:\[\d*\]|[_-]\d+)+$/, "");
        const keys = new Set(boxes.map(key).filter(Boolean));
        const names = new Set(ssids);
        for (const el of hiddenChecked) {
            const label = caption(el);
            const outside = separateList && !list.contains(el);
            const column = /(?:^|[^a-z])(?:columns?|cols)(?:[^a-z]|$)/i.test(el.name);
            const networkField = /ssid|(?:^|[^a-z])networks?(?:[^a-z]|$)/i.test(el.name + " " + el.id);
            if (
                keys.has(key(el)) ||
                names.has(label) ||
                bulkLabel(label) ||
                (!column && (!outside || networkField))
            )
                issues.add("ssidHidden");
        }
    }
    if (!boxes.length && !issues.has("ssidCaption")) issues.add("ssidEmpty");
    if (new Set(ssids).size !== ssids.length) issues.add("ssidDuplicate");
    if (command === "submit") {
        const selected = new Set(request.ssids);
        if (bulk?.checked && selected.size !== boxes.length) issues.add("ssidBulk");
        if (boxes.some((el, i) => el.indeterminate || el.checked !== selected.has(ssids[i])))
            issues.add("ssidMismatch");
    }
    const listIssue = [...issues].find(key => key.startsWith("ssid"));
    if (listIssue) return stop(listIssue);
    if (dateIssue) return stop(command === "submit" ? "changed" : "dates");
    if (issues.size) return stop("delivery");
    if (preparing) return state("choose", { ssids });
    if (!["fill", "submit"].includes(command)) return stop("form");

    const wanted = new Set(request.ssids);
    if (
        !wanted.size ||
        wanted.size !== request.ssids.length ||
        !request.title?.trim() ||
        !request.start ||
        !request.end ||
        request.ssids.some(s => !ssids.includes(s))
    )
        return stop("changed");
    if (command === "fill") {
        for (const [i, el] of boxes.entries()) {
            if (!el.isConnected) return stop("changed");
            if (el.checked !== wanted.has(ssids[i])) el.click();
        }
        for (const [el, value] of [
            [title, request.title],
            [start, request.start],
            [end, request.end]
        ]) {
            if (!el.isConnected) return stop("changed");
            el.value = value;
            notify(el);
        }
        return state("advance", { step: "verify" });
    }
    // Only an explicit Generate Report from the native picker reaches this command.
    if (request.title !== request.ssids.join(", ")) return stop("changed");
    if (action.dataset.acsSubmitted || action.getAttribute("aria-disabled") === "true")
        return stop("changed");
    action.dataset.acsSubmitted = "true";
    action.click();
    return state("waiting", { progress: "submitted" });
}
