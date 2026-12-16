-- Endpoint CivetWeb Lua: POST /api/salvar_iec61850.lua
-- Dependência: json.lua (biblioteca de decodificação JSON com json.decode).
-- Configure o caminho de saída em diretório não exposto pelo servidor web.

local json = require('json')
local OUTPUT_FILE = './config/iec61850_selecionadas.lua'
local MAX_BYTES = 1024 * 1024  -- 1 MiB

local function reply(status, message, body)
    mg.write('HTTP/1.1 ' .. status .. ' ' .. message .. '\r\n')
    mg.write('Content-Type: application/json; charset=utf-8\r\n')
    mg.write('Cache-Control: no-store\r\n')
    mg.write('Connection: close\r\n\r\n')
    mg.write(body)
end

local function escape_string(value)
    return string.format('%q', value):gsub('\\\n', '\\n')
end

local function serialize(value, indent, visited)
    indent = indent or 0
    visited = visited or {}
    local kind = type(value)
    if kind == 'nil' then return 'nil' end
    if kind == 'boolean' then return tostring(value) end
    if kind == 'number' then
        assert(value == value and value ~= math.huge and value ~= -math.huge, 'Número inválido')
        return tostring(value)
    end
    if kind == 'string' then return escape_string(value) end
    assert(kind == 'table', 'Tipo não serializável: ' .. kind)
    assert(not visited[value], 'Referência circular detectada')
    visited[value] = true

    local pad = string.rep(' ', indent)
    local nextpad = string.rep(' ', indent + 4)
    local parts = {'{'}
    local count = 0
    -- Ordena chaves para gerar arquivos reproduzíveis.
    local keys = {}
    for k in pairs(value) do
        assert(type(k) == 'string' or type(k) == 'number', 'Chave inválida')
        keys[#keys + 1] = k
    end
    table.sort(keys, function(a, b)
        if type(a) == type(b) then return a < b end
        return type(a) < type(b)
    end)
    for _, k in ipairs(keys) do
        local field = '[' .. serialize(k, 0, visited) .. ']'
        parts[#parts + 1] = '\n' .. nextpad .. field .. ' = ' .. serialize(value[k], indent + 4, visited) .. ','
        count = count + 1
    end
    if count > 0 then parts[#parts + 1] = '\n' .. pad end
    parts[#parts + 1] = '}'
    visited[value] = nil
    return table.concat(parts)
end

local function run()
    if mg.request_info.request_method ~= 'POST' then
        reply(405, 'Method Not Allowed', '{"ok":false,"error":"Use POST"}')
        return
    end

    local chunks, size = {}, 0
    while true do
        local chunk = mg.read()
        if not chunk or #chunk == 0 then break end
        size = size + #chunk
        if size > MAX_BYTES then
            reply(413, 'Payload Too Large', '{"ok":false,"error":"JSON excede 1 MiB"}')
            return
        end
        chunks[#chunks + 1] = chunk
    end

    if size == 0 then
        reply(400, 'Bad Request', '{"ok":false,"error":"Corpo vazio"}')
        return
    end

    local ok, data = pcall(json.decode, table.concat(chunks))
    if not ok or type(data) ~= 'table' or next(data) == nil then
        reply(400, 'Bad Request', '{"ok":false,"error":"JSON inválido ou seleção vazia"}')
        return
    end

    -- Verificação mínima do formato esperado (array de IEDs).
    for _, ied in ipairs(data) do
        if type(ied) ~= 'table' or type(ied.goose) ~= 'table' or type(ied.sv) ~= 'table' then
            reply(422, 'Unprocessable Entity', '{"ok":false,"error":"Estrutura de IED inválida"}')
            return
        end
    end

    local encoded = 'return ' .. serialize(data, 0) .. '\n'
    local temporary = OUTPUT_FILE .. '.tmp'
    local file, err = io.open(temporary, 'wb')
    if not file then error('Falha ao abrir arquivo temporário: ' .. tostring(err)) end
    local written, write_err = file:write(encoded)
    local closed, close_err = file:close()
    if not written or not closed then
        os.remove(temporary)
        error('Falha na escrita: ' .. tostring(write_err or close_err))
    end
    local renamed, rename_err = os.rename(temporary, OUTPUT_FILE)
    if not renamed then
        os.remove(temporary)
        error('Falha ao substituir configuração: ' .. tostring(rename_err))
    end
    reply(200, 'OK', '{"ok":true,"file":"iec61850_selecionadas.lua"}')
end

local ok, err = pcall(run)
if not ok then
    -- Registrar detalhes apenas no log do servidor, não no HTTP.
    io.stderr:write('salvar_iec61850.lua: ' .. tostring(err) .. '\n')
    reply(500, 'Internal Server Error', '{"ok":false,"error":"Falha ao salvar configuração"}')
end
