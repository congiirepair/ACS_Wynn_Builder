// Called once per operation, only in the Stations top-level document.
// No login values, session data or report content cross the browser boundary.
(request, offline) => {
    "use strict";
    const state = (page, more = {}) => ({page, ...more});
    const stop = reason => state("manual", {reason});
    if (window !== top || (offline ? location.href !== "about:blank" :
        location.origin !== "https://airwave.coxhn.net")) return stop("site");
    const all = (selector, root = document) => Array.from(root.querySelectorAll(selector));
    const shown = el => !!el?.getClientRects().length && getComputedStyle(el).visibility !== "hidden";
    const single = list => list.length === 1 ? list[0] : null;
    const text = el => (el?.innerText || el?.textContent || "").replace(/\s+/g, " ").trim();
    const name = el => ((el.matches("input") ? el.value : text(el)) || el.getAttribute("aria-label") || el.title).trim();
    const links = all("a,button,[role=button],input[type=submit],input[type=button]")
        .filter(el => shown(el) && !el.disabled);
    const button = label => single(links.filter(el => name(el) === label));
    if (all("input[type=password]").some(shown)) return state("login");
    const words = document.body.innerText;
    const command = request.command;
    const pdf = button("PDF export"), print = button("Print report");
    if (pdf && print && /Generated on/i.test(words)) {
        if (command === "pdf") pdf.click();
        if (command === "print") print.click();
        return state("detail");
    }
    if (command === "pdf" || command === "print") return stop("detail");
    const preparing = command === "prepare";
    const follow = (el, step) => {
        if (!el || request.previous === step) return stop("navigation");
        el.click();
        return state("advance", {step});
    };
    if (/Generated reports\s*:/i.test(words) && /GENERATION TIME/i.test(words) && !preparing) {
        const row = request.title && single(all("tr").filter(r =>
            all("td",r).some(cell => text(cell) === request.title)));
        return state(row && /\bPending\b/i.test(text(row)) ? "pending" : "generated");
    }
    if (/Report definitions\s*:/i.test(words) && /New Report Definition/i.test(words)) {
        return preparing ? follow(button("Add"),"add") : state("definitions");
    }
    if (!button("Add and Run") || !/Report Definition/i.test(words)) {
        if (!preparing) return state("home");
        const definitions = button("Definitions") || button("Report Definitions");
        if (definitions && /Reports/i.test(words)) return follow(definitions,"definitions");
        return follow(button("Reports"),"reports");
    }
    if (command === "inspect") return state("form");

    // Match a label and its own controls, never a field by its screen position.
    const clean = s => s.replace(/:$/, "").trim();
    const labels = all("td,th,label,legend,span,div,dt,b,strong").filter(el =>
        el.childElementCount < 4 && el.textContent.length < 100 && shown(el));
    function field(pattern, selector) {
        for (const label of labels.filter(el => pattern.test(clean(text(el))))) {
            if (label.control?.matches(selector)) return label.control;
            for (let row = label; row && row !== document.body; row = row.parentElement) {
                const items = all(selector,row).filter(shown);
                if (items.length) return single(items);
                if (row.matches("tr,fieldset,form")) break;
            }
        }
        return null;
    }
    const input = 'input:not([type]),input[type=text],input[type=search]';
    const title = field(/^Title$/,input);
    const type = field(/^Type$/,"select");
    if (!title || !type || text(type.selectedOptions[0]) !== "Custom" || !words.includes("Custom Options"))
        return stop("custom");
    if ((preparing || command === "fill") && title.value.trim()) return stop("existing");

    // Restrict drag targets to the box headed Selected Options.
    function selectedBox() {
        const heading = labels.find(el => text(el) === "Selected Options");
        if (!heading) return null;
        const cell = heading.closest("th,td");
        const column = cell?.parentElement.nextElementSibling?.cells?.[cell.cellIndex];
        const box = column || heading.nextElementSibling || cell?.querySelector("ul,ol,[role=list]") ||
            heading.parentElement.nextElementSibling;
        if (!box || text(box).includes("Available Options") || text(box).includes("Report Restrictions"))
            return null;
        return all("ul,div,ol,td,[role=list]",box).find(el => shown(el) &&
            el.clientHeight >= 80 && el.clientWidth >= 120) || box;
    }
    const box = selectedBox();
    if (!box) return stop("widgets");
    const widgets = ["Client Count","Usage by SSID"];
    const selected = text(box).replace(/Network Usage\s*:\s*/g,"Network Usage: ");
    let extra = selected;
    for (const widget of widgets) extra = extra.replace("Network Usage: " + widget,"").trim();
    if (extra) return stop("widgets");

    function drag(item) {
        // Let AirWave's own handlers create the widget and its dependent controls.
        // Older AirWave versions can use mouse-based drag rather than HTML5.
        box.scrollIntoView({block:"center"});
        const center = el => {
            const r = el.getBoundingClientRect();
            return {clientX:r.left+r.width/2,clientY:r.top+r.height/2,bubbles:true,cancelable:true,view:window};
        };
        const from = center(item), to = center(box);
        if (item.draggable || item.closest('[draggable=true]')) {
            const dataTransfer = new DataTransfer();
            const send = (el,event,pos) => el.dispatchEvent(new DragEvent(event,{...pos,dataTransfer}));
            send(item,"dragstart",from);
            send(box,"dragenter",to);
            send(box,"dragover",to);
            send(box,"drop",to);
            send(item,"dragend",to);
        } else {
            const mouse = (el,event,pos) => el.dispatchEvent(new MouseEvent(event,
                {...pos,buttons:event === "mouseup" ? 0 : 1,button:0}));
            mouse(item,"mousedown",from);
            mouse(item,"mousemove",{...from,clientX:from.clientX+12});
            mouse(box,"mousemove",to);
            mouse(box,"mouseup",to);
        }
    }
    for (const widget of widgets) {
        if (selected.includes("Network Usage: " + widget)) continue;
        if (!preparing) return stop("widgets");
        const item = single(all("a,span,li,div,td,[draggable=true]").filter(el =>
            el.childElementCount === 0 && text(el) === widget && shown(el) && !box.contains(el)));
        if (!item) {
            const heading = labels.find(el => text(el) === "Network Usage");
            const expand = heading?.parentElement.querySelector('img,[aria-expanded=false]');
            if (expand && request.previous !== "expand") return follow(expand,"expand");
            return stop("widgets");
        }
        if (request.previous === widget) return stop("widgets");
        drag(item);
        return state("advance",{step:widget});
    }
    const ssidLabel = /^(?:Filter by |Limit to |Restrict to )?SSIDs?(?: Filter| Restriction)?$/i;
    const choice = value => clean(value).replace(/^[- ]+|[- ]+$/g,"").replace(/ SSIDs?$/i,"").toLowerCase();
    const caption = el => {
        const label = el.labels?.[0];
        if (label) return label.textContent.trim();
        if (el.nextSibling?.nodeType === Node.TEXT_NODE && el.nextSibling.textContent.trim())
            return el.nextSibling.textContent.trim();
        const sibling = el.nextElementSibling;
        return sibling?.matches("span,label") ? sibling.textContent.trim() : "";
    };
    const notify = el => {
        for (const event of ["input","change"]) el.dispatchEvent(new Event(event,{bubbles:true}));
    };
    const filter = field(ssidLabel,"select");
    let filterRow;
    if (filter) {
        filterRow = filter.closest("tr,fieldset") || filter.parentElement;
        const option = single(Array.from(filter.options).filter(o => choice(text(o)) === "selected"));
        if (!option || option.disabled || filter.disabled) return stop("filter");
        if (!option.selected) {
            if (!preparing || request.previous === "filter") return stop("filter");
            option.selected = true;
            notify(filter);
            return state("advance",{step:"filter"});
        }
    } else {
        const radio = single(all("input[type=radio]").filter(el => shown(el) &&
            choice(caption(el)) === "selected" &&
            /ssid/i.test(el.name + " " + text(el.closest("tr,fieldset")?.firstElementChild))));
        if (!radio || radio.disabled) return stop("filter");
        filterRow = radio.closest("tr,fieldset") || radio.parentElement;
        if (!radio.checked) {
            if (!preparing || request.previous === "filter") return stop("filter");
            return follow(radio,"filter");
        }
    }

    const usage = labels.find(el => text(el) === "Usage by SSID:" && !box.contains(el));
    const before = (a,b) => !!(a.compareDocumentPosition(b) & Node.DOCUMENT_POSITION_FOLLOWING);
    if (!usage || !before(filterRow,usage)) return stop("ssids");
    const boxes = all("input[type=checkbox]").filter(el => before(filterRow,el) && before(el,usage));
    const ssids = boxes.map(caption);
    if (!ssids.length || boxes.some(el => el.disabled || !shown(el)) ||
        new Set(ssids).size !== ssids.length || ssids.some(s => !s || /^(?:select all|all ssids)$/i.test(s)))
        return stop("ssids");
    const start = field(/^Report Start$/,input), end = field(/^Report End$/,input);
    if (!start || !end || new Set([start,end,title]).size !== 3 ||
        [start,end,title].some(el => el.readOnly || el.disabled)) return stop("dates");
    if (preparing) return state("choose",{ssids,checked:ssids.filter((_,i) => boxes[i].checked)});
    if (!["fill","verify"].includes(command)) return stop("form");

    const wanted = new Set(request.ssids);
    if (!wanted.size || !request.title.trim() || !request.start || !request.end ||
        request.ssids.some(s => !ssids.includes(s))) return stop("changed");
    if (command === "fill") {
        for (const [i,el] of boxes.entries()) {
            if (!el.isConnected) return stop("changed");
            if (el.checked !== wanted.has(ssids[i])) el.click();
        }
        for (const [el,value] of [[title,request.title],[start,request.start],[end,request.end]]) {
            if (!el.isConnected) return stop("changed");
            el.value = value;
            notify(el);
        }
        return state("advance",{step:"verify"});
    }
    if (boxes.some((el,i) => el.checked !== wanted.has(ssids[i])) ||
        title.value !== request.title || start.value !== request.start || end.value !== request.end)
        return stop("changed");
    // The operator makes the only submission from the visible AirWave form.
    start.scrollIntoView({block:"center"});
    return state("review");
}
