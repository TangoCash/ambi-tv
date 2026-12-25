-- Ambi-TV-Steuerung
-- Idee: Tischi
-- Realisierung: SnowHead
-- Lizenz: GPL 2
-- Version: 2.0
-- Stand: 25.12.2026
--
-- Benötigt ein ambi-tv mit API (/api/status und /api/set, siehe README.md).

local json = require "json"
local posix = require "posix"

local confFile = "/var/tuxbox/config/ambi-tv.conf"
local config = configfile.new()
local conf = { RaspyIP = "192.168.178.230", Port = "8080" }
local confChanged = false
local state = nil	-- letzte Antwort von ambi-tv
local reopen = false	-- Hauptmenü mit neuen Werten noch einmal öffnen
local m = nil

-- Bits des Spektrum-Filters
local FALLOFF, AVERAGE, INTEGRAL = 1, 2, 4

-- ---------------------------------------------------------------- Verbindung

local function trim(s)
	return (tostring(s or ""):gsub("^%s+", ""):gsub("%s+$", ""))
end

local function urlencode(s)
	return (tostring(s):gsub("[^%w%.%-_]", function(c) return string.format("%%%02X", string.byte(c)) end))
end

-- Anfrage an die API, liefert die Antwort als Tabelle oder nil
local function request(path)
	local host, port = trim(conf.RaspyIP), trim(conf.Port)

	-- landet in einer Shell-Zeile, also nur zulassen, was in Adressen vorkommt
	if not host:match("^[%w%.%-]+$") or not port:match("^%d+$") then
		return nil
	end

	local p = io.popen("wget -q -T 5 -Y off -O - 'http://" .. host .. ":" .. port .. path .. "' 2>/dev/null", "r")
	if not p then
		return nil
	end
	local data = p:read("*a")
	p:close()
	if not data or data == "" then
		return nil
	end

	local ok, answer = pcall(function() return json:decode(data) end)
	if ok and type(answer) == "table" and type(answer.values) == "table" and type(answer.modes) == "table" then
		return answer
	end
	return nil
end

local function message(text, icon)
	local h = hintbox.new{ title="Ambi-TV", text=text, icon=icon or "info" }
	h:paint()
	return h
end

local function show_error(text)
	local h = message(text, "error")
	posix.sleep(3)
	h:hide()
end

local function refresh()
	state = request("/api/status")
	return state ~= nil
end

local function send(key, value)
	local answer = request("/api/set?" .. key .. "=" .. urlencode(value))
	if answer then
		state = answer
		return true
	end
	show_error("Die Einstellung wurde nicht übernommen.")
	return false
end

-- ---------------------------------------------------------------- Einstellungen des Plugins

local function loadConfig()
	config:loadConfig(confFile)
	conf.RaspyIP = config:getString("RaspyIP", conf.RaspyIP)
	conf.Port = config:getString("Port", conf.Port)
end

local function saveConfig()
	if confChanged then
		config:setString("RaspyIP", trim(conf.RaspyIP))
		config:setString("Port", trim(conf.Port))
		config:saveConfig(confFile)
		confChanged = false
	end
end

-- ---------------------------------------------------------------- Aktionen der Menüs (global, neutrino ruft sie über den Namen auf)

function set_mode(id)
	if send("mode", id) then
		reopen = true
		return MENU_RETURN.EXIT
	end
	return MENU_RETURN.REPAINT
end

function set_value(key, value)
	send(key, trim(value))
end

function set_filter(bit, value)
	local bits = tonumber(bit)
	local filter = state.values.smoothing
	local is_on = math.floor(filter / bits) % 2 == 1
	if (value == "ein") ~= is_on then
		filter = is_on and filter - bits or filter + bits
		send("smoothing", string.format("%d", filter))
	end
end

function set_linear(key, value)
	send("linear", value == "ein" and "1" or "0")
end

function set_network(key, value)
	conf[key] = trim(value)
	confChanged = true
end

-- ---------------------------------------------------------------- Menüs

-- Ganzzahlen ohne Nachkommastelle, Gammawerte immer mit zwei
local function number_text(key)
	return string.format(key:match("^gamma") and "%.2f" or "%.0f", state.values[key])
end

local function add_number(menu, key, name, size, icon, rc)
	if state.values[key] == nil then
		return
	end
	menu:addItem{type="stringinput", action="set_value", id=key, value=number_text(key),
		valid_chars=(key:match("^gamma") and "0123456789." or "0123456789"), size=size, name=name, icon=icon, directkey=RC[rc]}
end

local function on_off(value)
	return value and "ein" or "aus"
end

function color_menu()
	m:hide()
	local l = menu.new{name="Farbeinstellungen", has_shadow=true}
	l:addItem{type="back"}
	l:addItem{type="separatorline", name="Intensität"}
	add_number(l, "intensity-red", "Rot in %", 3, "btn_red", "red")
	add_number(l, "intensity-green", "Grün in %", 3, "btn_green", "green")
	add_number(l, "intensity-blue", "Blau in %", 3, "btn_yellow", "yellow")
	l:addItem{type="separatorline", name="Mindestintensität"}
	add_number(l, "intensity-min-red", "Rot in %", 3, "btn_blue", "blue")
	add_number(l, "intensity-min-green", "Grün in %", 3, "1", "1")
	add_number(l, "intensity-min-blue", "Blau in %", 3, "2", "2")
	l:addItem{type="separatorline", name="Gamma"}
	add_number(l, "gamma-red", "Rot", 4, "3", "3")
	add_number(l, "gamma-green", "Grün", 4, "4", "4")
	add_number(l, "gamma-blue", "Blau", 4, "5", "5")
	l:exec()
	return MENU_RETURN.REPAINT
end

function audio_menu()
	m:hide()
	local filter = state.values.smoothing
	local a = menu.new{name="Audioeinstellungen", has_shadow=true}
	a:addItem{type="back"}
	a:addItem{type="separatorline"}
	add_number(a, "sensitivity", "Empfindlichkeit in %", 4, "btn_red", "red")
	a:addItem{type="chooser", action="set_linear", options={ "ein", "aus" }, id="linear", value=on_off(state.values.linear == 1), name="Linear", icon="btn_green", directkey=RC["green"]}
	a:addItem{type="separatorline", name="Filter"}
	a:addItem{type="chooser", action="set_filter", options={ "ein", "aus" }, id=tostring(FALLOFF), value=on_off(filter % 2 >= 1), name="Falloff", icon="1", directkey=RC["1"]}
	a:addItem{type="chooser", action="set_filter", options={ "ein", "aus" }, id=tostring(AVERAGE), value=on_off(filter % 4 >= 2), name="Average", icon="2", directkey=RC["2"]}
	a:addItem{type="chooser", action="set_filter", options={ "ein", "aus" }, id=tostring(INTEGRAL), value=on_off(filter % 8 >= 4), name="Integral", icon="3", directkey=RC["3"]}
	a:exec()
	return MENU_RETURN.REPAINT
end

function network_menu()
	m:hide()
	local ne = menu.new{name="Netzwerkeinstellungen", has_shadow=true}
	ne:addItem{type="back"}
	ne:addItem{type="separatorline", name="Adresse von ambi-tv"}
	ne:addItem{type="stringinput", action="set_network", id="RaspyIP", value=conf.RaspyIP, sms=1, name="IP/Hostname", icon="btn_red", directkey=RC["red"]}
	ne:addItem{type="stringinput", action="set_network", id="Port", value=conf.Port, valid_chars="0123456789", size=5, name="Port (Standard 8080)", icon="btn_green", directkey=RC["green"]}
	ne:exec()
	if confChanged then
		saveConfig()
		reopen = true
		return MENU_RETURN.EXIT
	end
	return MENU_RETURN.REPAINT
end

local function main_menu()
	local h = message("aktuelle Einstellungen werden abgefragt ...")
	local connected = refresh()
	h:hide()

	m = menu.new{name="Ambi-TV Steuerung", has_shadow=true}
	m:addItem{type="back"}

	if not connected then
		m:addItem{type="separatorline", name="Keine Verbindung zu Ambi-TV!"}
		m:addItem{type="separatorline", name="Netzwerkeinstellung überprüfen!"}
	else
		local current = "aus"
		for _, mode in ipairs(state.modes) do
			if state.on and mode.id == state.mode then
				current = mode.title
			end
		end
		if type(state.waiting_for) == "string" then
			m:addItem{type="separatorline", name="Video-Grabber nicht erreichbar, wird gesucht"}
		end
		m:addItem{type="separatorline", name="Modus: " .. current}

		for i, mode in ipairs(state.modes) do
			local id = string.format("%d", mode.id)
			if i < 10 then
				m:addItem{type="forwarder", action="set_mode", name=mode.title, id=id, icon=tostring(i), directkey=RC[tostring(i)]}
			else
				m:addItem{type="forwarder", action="set_mode", name=mode.title, id=id}
			end
		end
		m:addItem{type="forwarder", action="set_mode", name="Ausschalten", id="off", icon="0", directkey=RC["0"]}

		m:addItem{type="separatorline", name="Parameter"}
		add_number(m, "brightness", "Helligkeit in %", 3, "btn_red", "red")
		if state.values["gamma-red"] ~= nil then
			m:addItem{type="forwarder", action="color_menu", name="Farbeinstellungen", icon="btn_green", directkey=RC["green"]}
		end
		if state.values.smoothing ~= nil then
			m:addItem{type="forwarder", action="audio_menu", name="Audioeinstellungen", icon="btn_yellow", directkey=RC["yellow"]}
		end
	end

	m:addItem{type="forwarder", action="network_menu", name="Netzwerkeinstellungen", icon="btn_blue", directkey=RC["blue"]}
	m:exec()
	m:hide()
end

loadConfig()
repeat
	reopen = false
	main_menu()
until not reopen
saveConfig()
