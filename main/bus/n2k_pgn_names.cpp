// Short French names of the common NMEA2000 PGNs (debug page).

#include "n2k_stats.h"

namespace {

struct PgnName {
  uint32_t pgn;
  const char *name;
};
const PgnName kNames[] = {
    {59392, "ISO acquit."},     {59904, "ISO requête"},    {60160, "ISO transport"},  {60416, "ISO transport"},
    {60928, "Adresse"},         {65240, "Adresse cmd"},    {126208, "Fonction grp"},  {126464, "Liste PGN"},
    {126720, "Propriétaire"},   {126983, "Alerte"},        {126984, "Alerte réponse"},{126985, "Alerte texte"},
    {126992, "Heure système"},  {126993, "Heartbeat"},     {126996, "Info produit"},  {126998, "Info config"},
    {127233, "Homme à la mer"}, {127237, "Pilote"},        {127245, "Barre"},         {127250, "HDG"},
    {127251, "Giration"},       {127252, "Pilonnement"},   {127257, "Attitude"},      {127258, "Déclinaison"},
    {127488, "Moteur rapide"},  {127489, "Moteur"},        {127493, "Transmission"},  {127497, "Moteur trajet"},
    {127501, "État binaire"},   {127505, "Niveau fluide"}, {127506, "Batterie détail"},{127507, "Chargeur"},
    {127508, "Batterie"},       {127513, "Config batterie"},{128000, "Dérive"},       {128259, "STW"},
    {128267, "Profondeur"},     {128275, "Loch"},          {129025, "Position"},      {129026, "COG / SOG"},
    {129029, "GNSS"},           {129033, "Heure locale"},  {129038, "AIS A position"},{129039, "AIS B position"},
    {129040, "AIS B étendu"},   {129041, "AIS balise"},    {129044, "Datum"},         {129045, "Datum util."},
    {129283, "XTE"},            {129284, "Navigation"},    {129285, "Route / WP"},    {129291, "Courant"},
    {129539, "GNSS DOP"},       {129540, "Satellites"},    {129793, "AIS UTC"},       {129794, "AIS A statique"},
    {129798, "AIS SAR"},        {129801, "AIS message"},   {129802, "AIS diffusion"}, {129809, "AIS B nom"},
    {129810, "AIS B statique"}, {130060, "Étiquette"},     {130074, "WP liste"},      {130306, "Vent"},
    {130310, "Environnement"},  {130311, "Environnement"}, {130312, "Température"},   {130313, "Humidité"},
    {130314, "Pression"},       {130316, "Température"},   {130323, "Météo"},         {130577, "Direction"},
    {130578, "Vitesses"},
};

}  // namespace

const char *N2kStats_PgnName(uint32_t pgn) {
  for (const PgnName &p : kNames) {
    if (p.pgn == pgn) return p.name;
  }
  if ((pgn >= 61184 && pgn <= 61439) || (pgn >= 65280 && pgn <= 65535) || pgn == 126720 ||
      (pgn >= 130816 && pgn <= 131071)) {
    return "Propriétaire";
  }
  return "";
}
