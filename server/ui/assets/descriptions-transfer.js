/** Reads donor-format description CSV and portable JSON without changing authored text. */
window.ChimDescriptionTransfer = (() => {
    'use strict';
    const FORMAT = 'chevo-item-descriptions-1', MAX_BYTES = 4194304, MAX_ROWS = 2000;
    const columns = ['plugin','baseid','name','description'];
    const csvWarning = 'CSV turns null values into empty text. Use JSON for a complete backup that preserves nulls.';

    // Bound both incoming bytes and generated downloads before parsing or offering a file.
    function bound(text) {
        if (new TextEncoder().encode(text).length > MAX_BYTES) throw new Error('Description transfer exceeds 4 MiB.');
        return text;
    }
    function decode(buffer) {
        if (buffer.byteLength > MAX_BYTES) throw new Error('Choose a file no larger than 4 MiB.');
        let text;
        try { text = new TextDecoder('utf-8',{fatal:true}).decode(buffer).replace(/^\uFEFF/,''); }
        catch { throw new Error('Choose UTF-8 CSV or JSON. Convert other encodings to UTF-8 first.'); }
        if (text.trimStart().startsWith('{')) {
            let body;
            try { body = JSON.parse(text); } catch { throw new Error('Invalid description JSON.'); }
            if (!body || body.format !== FORMAT || Object.keys(body).some(key=>!['format','rows'].includes(key))) throw new Error('Choose a chevo-item-descriptions-1 JSON export.');
            checkRows(body.rows);
            return {body,warnings:[],kind:'JSON'};
        }
        let data;
        try { data = window.ChimConnectorCSV.parse(text); }
        catch { data = window.ChimConnectorCSV.parse(text,true); }
        const header = data.shift()?.map(value=>value.trim().toLowerCase());
        if (!header || header.length !== 4 || header.some((name,index)=>name !== columns[index])) throw new Error('CSV header must be plugin,baseid,name,description in that order.');
        checkRows(data);
        const rows = data.map((row,index)=>{
            if (row.length !== 4) throw new Error('CSV row ' + (index+2) + ' needs exactly four columns.');
            return Object.fromEntries(columns.map((field,i)=>[field,row[i]]));
        });
        return {body:{format:FORMAT,rows},warnings:[csvWarning,'Wildcard keys and runtime FormIDs are refused. Use the plugin and its exact local base FormID.'],kind:'CSV'};
    }
    function checkRows(rows) {
        if (!Array.isArray(rows) || !rows.length || rows.length > MAX_ROWS) throw new Error('Import needs 1–2000 description rows.');
    }
    function encode(body,kind) {
        if (!body || body.format !== FORMAT || !Array.isArray(body.rows) || body.rows.length > MAX_ROWS) throw new Error('Invalid complete description export.');
        if (kind === 'json') return bound(JSON.stringify(body));
        const cell = value => '"' + String(value ?? '').replaceAll('"','""') + '"';
        return bound([columns.map(cell).join(','),...body.rows.map(row=>columns.map(field=>cell(row[field])).join(','))].join('\r\n')+'\r\n');
    }
    function download(text,kind,name = 'custom-descriptions') {
        const href = URL.createObjectURL(new Blob([bound(text)],{type:kind === 'json' ? 'application/json;charset=utf-8' : 'text/csv;charset=utf-8'}));
        const anchor = document.createElement('a'); anchor.href = href; anchor.download = name+'.'+kind; anchor.hidden=true;
        document.body.append(anchor); anchor.click(); anchor.remove();
        setTimeout(()=>URL.revokeObjectURL(href),1000);
    }
    function example() {
        return encode({format:FORMAT,rows:[
            {plugin:'Skyrim.esm',baseid:'0001397E',name:'Iron Sword',description:'A standard iron sword with a worn leather grip.'},
            {plugin:'Skyrim.esm',baseid:'00064B3F',name:'Apple',description:'A fresh red apple with a crisp texture.'}
        ]},'csv');
    }
    return {FORMAT,MAX_BYTES,MAX_ROWS,csvWarning,decode,encode,download,example};
})();
