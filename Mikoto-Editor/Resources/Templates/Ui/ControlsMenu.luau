-- The menu where players change the keys and buttons of the game's input actions ( Project Settings > Input ).
--
-- A game opens it from anywhere:    Actor.Find( "Controls menu" ):SetActive( true )
-- and it is open for as long as:    Actor.Find( "Controls menu" ).ActiveSelf
--
-- The canvas on the same actor can look any way you like. Only the names of its elements have to stay: "Action 1",
-- "Key 1.1" and so on for the rows, "Hint", "Back", "Reset all", "Previous" and "Next". With more rows, change ROWS.
local ControlsMenu = {
    Properties = {
        OpenAtStart = { Default = true, Tooltip = "Whether it shows when the scene starts. Without it, another script opens it." },
    },
}

local ROWS = 8
local KEYS = 3

-- What players read instead of an action's own name. An action that goes both ways, such as Horizontal, has two rows:
-- "Horizontal -" and "Horizontal +".
local NAMES = {
    [ "Horizontal -" ] = "Left",
    [ "Horizontal +" ] = "Right",
    [ "Vertical -" ] = "Back",
    [ "Vertical +" ] = "Forward",
}

local CHOOSE = "Choose a key to change it."
local PRESS = "Press the new key or button. Escape leaves it as it was."
local WAITING = "..."
local FREE = "+"

-- ---------------------------------------------------------------- The rows

-- One row for each action, and for each way of an action that goes both ways.
local function readRows()
    local rows = {}

    for index = 0, Controls.ActionCount - 1 do
        local action = Controls.GetActionName( index )
        local down, up = {}, {}

        for binding = 0, Controls.GetBindingCount( action ) - 1 do
            table.insert( if Controls.IsNegative( action, binding ) then down else up, binding )
        end

        if #down > 0 then
            table.insert( rows, { Action = action, Name = `{action} -`, Bindings = down, IsNegative = true } )
            table.insert( rows, { Action = action, Name = `{action} +`, Bindings = up, IsNegative = false } )
        else
            table.insert( rows, { Action = action, Name = action, Bindings = up, IsNegative = false } )
        end
    end

    return rows
end

function ControlsMenu:GetLastPage()
    return math.max( math.ceil( #self.Rows / ROWS ) - 1, 0 )
end

function ControlsMenu:Show()
    self.Rows = readRows()
    self.Page = math.min( self.Page, self:GetLastPage() )

    for line = 1, ROWS do
        local row = self.Rows[ self.Page * ROWS + line ]
        self.Canvas:SetVisible( `Action {line}`, row ~= nil )

        if row then
            self.Canvas:SetText( `Action {line}`, NAMES[ row.Name ] or row.Name )
        end

        for key = 1, KEYS do
            local name = `Key {line}.{key}`
            local binding = row and row.Bindings[ key ]
            -- The first free place adds one more key.
            self.Canvas:SetVisible( name, row ~= nil and key <= #row.Bindings + 1 )
            self.Canvas:SetText( name, if binding then Controls.GetBindingName( row.Action, binding ) else FREE )
        end
    end

    self.Canvas:SetVisible( "Previous", self.Page > 0 )
    self.Canvas:SetVisible( "Next", self.Page < self:GetLastPage() )
end

-- ---------------------------------------------------------------- Changing a key

function ControlsMenu:Change( row, key, element )
    local binding = row.Bindings[ key ] or Controls.GetBindingCount( row.Action )

    if Controls.Rebind( row.Action, binding, row.IsNegative ) then
        self.Changing = { Action = row.Action, Binding = binding }
        self.Canvas:SetText( element, WAITING )
        self.Canvas:SetText( "Hint", PRESS )
    end
end

function ControlsMenu:Finish()
    local changed = self.Changing
    local other = Controls.FindOther( changed.Action, changed.Binding )
    self.Changing = nil
    self:Show()
    self.Canvas:SetText( "Hint", if other ~= "" then `{Controls.GetBindingName( changed.Action, changed.Binding )} is also used for {other}.` else CHOOSE )
    GameSettings.Save()
end

-- ---------------------------------------------------------------- What the engine calls

function ControlsMenu:Awake()
    self.Canvas = self.Actor:GetComponent( "Canvas" )
    self.Page = 0
    self.Rows = {}
end

function ControlsMenu:OnEnable()
    self.Changing = nil
    self:Show()
    self.Canvas:SetText( "Hint", CHOOSE )
    self.Canvas:Focus( "Back" )
end

function ControlsMenu:OnDisable()
    Controls.CancelRebind()
end

function ControlsMenu:Start()
    if not self.OpenAtStart then
        self.Actor:SetActive( false )
    end
end

function ControlsMenu:Update()
    if Controls.IsRebinding then
        return
    end

    if self.Changing then
        self:Finish()
        return
    end

    if self.Canvas:WasClicked( "Back" ) or self.Canvas:WasCancelled() then
        self.Actor:SetActive( false )
        return
    end

    if self.Canvas:WasClicked( "Reset all" ) then
        Controls.ResetAll()
        GameSettings.Save()
        self:Show()
        self.Canvas:SetText( "Hint", CHOOSE )
    end

    if self.Canvas:WasClicked( "Previous" ) then
        self.Page -= 1
        self:Show()
    elseif self.Canvas:WasClicked( "Next" ) then
        self.Page += 1
        self:Show()
    end

    for line = 1, ROWS do
        local row = self.Rows[ self.Page * ROWS + line ]

        for key = 1, KEYS do
            if row and self.Canvas:WasClicked( `Key {line}.{key}` ) then
                self:Change( row, key, `Key {line}.{key}` )
                return
            end
        end
    end
end

return ControlsMenu
