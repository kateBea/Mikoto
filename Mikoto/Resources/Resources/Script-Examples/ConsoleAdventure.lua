-- A tiny text adventure in the Console, told by a coroutine: each line waits a little before the
-- next, as WaitForSeconds pauses a routine without stopping the frame.
local ConsoleAdventure = {
    Properties = {
        LineDelay = { Default = 0.6, Tooltip = "Seconds between lines." },
        PlayerName = { Default = "Adventurer" },
    },
}

function ConsoleAdventure:Start()
    self.health = 100
    self.inventory = {}
    self:StartCoroutine( self.Tell )
end

function ConsoleAdventure:Say( text )
    Debug.Log( text )
    coroutine.yield( WaitForSeconds( self.LineDelay ) )
end

function ConsoleAdventure:Status()
    self:Say( string.format( "%s | Health: %d | Inventory: %s", self.PlayerName, self.health, table.concat( self.inventory, ", " ) ) )
end

function ConsoleAdventure:PickUp( item )
    table.insert( self.inventory, item )
    self:Say( "You picked up a " .. item .. "." )
end

function ConsoleAdventure:Encounter( enemy, damage )
    self:Say( "A wild " .. enemy .. " appears!" )
    self.health = self.health - damage
    self:Say( "The " .. enemy .. " attacks you for " .. damage .. " damage!" )

    if self.health <= 0 then
        self:Say( "You have been defeated..." )
        return false
    end

    self:Say( "You barely survive and escape!" )
    return true
end

function ConsoleAdventure:Tell()
    self:Say( "Welcome to the Lua Console Adventure!" )
    self:Status()
    self:PickUp( "Torch" )
    self:PickUp( "Old Key" )

    if not self:Encounter( "Goblin", 15 ) then
        return
    end

    self:Status()
    self:Say( "You find a locked door. The key fits perfectly." )
    self:Say( "Inside the room, you see a chest filled with gold!" )
    self:PickUp( "Gold Coins" )
    self:Status()
    self:Say( "Congratulations! You survived your first adventure." )
end

return ConsoleAdventure
