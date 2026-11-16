
-- config_canais.lua
canais_config = {
    analogicos = {
        { nome = "I_", fase = "Vm", unidade = "A" },
        { nome = "I_", fase = "Az", unidade = "A" },
        { nome = "I_", fase = "Br", unidade = "A" },
        { nome = "I_", fase = "N", unidade = "A" },
        { nome = "V_", fase = "Vm", unidade = "V" },
        { nome = "V_", fase = "Az", unidade = "V" },
        { nome = "V_", fase = "Br", unidade = "V" },
        { nome = "V_", fase = "N", unidade = "V" }
    },
    digitais = {
        { nome = "Trip_87V", fase = "", ccbm = "TRIP" },
        { nome = "Status_DJ", fase = "", ccbm = "52a" }
    }
}
