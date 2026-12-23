#!/usr/bin/env python3
"""Pilote de parties/matchs UCI pour Candide-NNUE (porte 4 et porte 5 du brief).

Protocole (inspiré de SYBIL-TOM/nnue/match.py, arbitre indépendant python-chess) :
- deux moteurs UCI lancés en sous-processus ;
- à chaque demi-coup : « position fen <FEN> » puis « go movetime <ms> » ;
- le coup « bestmove » est validé contre les coups légaux de python-chess :
  coup illégal ou absence de bestmove dans le délai = défaite de son auteur ;
- fin de partie : mat, pat, matériel insuffisant, nulle réclamable
  (triple répétition / règle des 50 coups), ou plafond de demi-coups = nulle ;
- les parties sont enregistrées en PGN.

Usage :
  python pilote.py partie  <exeA> <exeB> [movetime_ms] [plafond_plies]
  python pilote.py match   <exeA> <exeB> <nb_parties> <movetime_ms> <fichier.pgn> [plafond_plies]

En match, les couleurs alternent à chaque partie et les ouvertures (liste
OPENINGS, reprises du protocole SYBIL-TOM) sont jouées depuis la position
initiale, chaque ouverture avec les deux couleurs.
"""
import chess
import chess.pgn
import queue
import subprocess
import sys
import threading
import time

OPENINGS = [
    "e2e4 e7e5 g1f3 b8c6 f1b5", "e2e4 e7e5 g1f3 b8c6 f1c4", "e2e4 c7c5 g1f3 d7d6 d2d4",
    "e2e4 c7c5 b1c3 b8c6", "e2e4 e7e6 d2d4 d7d5", "e2e4 c7c6 d2d4 d7d5", "e2e4 d7d5 e4d5 d8d5",
    "e2e4 g8f6 e4e5 f6d5", "e2e4 d7d6 d2d4 g8f6", "d2d4 d7d5 c2c4 e7e6", "d2d4 d7d5 c2c4 c7c6",
    "d2d4 d7d5 c2c4 d5c4", "d2d4 g8f6 c2c4 e7e6 g1f3", "d2d4 g8f6 c2c4 g7g6 b1c3 f8g7",
    "d2d4 g8f6 c2c4 c7c5 d4d5", "d2d4 f7f5 g2g3 g8f6", "c2c4 e7e5 b1c3 g8f6", "c2c4 c7c5 g1f3 g8f6",
    "g1f3 d7d5 g2g3 g8f6", "e2e4 e7e5 f2f4 e5f4", "e2e4 e7e5 b1c3 g8f6", "d2d4 g8f6 g1f3 e7e6 c1g5",
    "e2e4 c7c5 g1f3 e7e6 d2d4 c5d4", "b2b3 e7e5 c1b2 b8c6",
]


class Engine:
    def __init__(self, path, nom):
        self.nom = nom
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL, text=True, bufsize=1)
        self.q = queue.Queue()
        self.t = threading.Thread(target=self._lire, daemon=True)
        self.t.start()
        self.envoyer("uci")
        self.attendre("uciok", 10)
        self.envoyer("isready")
        self.attendre("readyok", 10)

    def _lire(self):
        for ligne in self.p.stdout:
            self.q.put(ligne.rstrip("\n"))
        self.q.put(None)

    def envoyer(self, s):
        try:
            self.p.stdin.write(s + "\n")
            self.p.stdin.flush()
        except (BrokenPipeError, OSError):
            pass

    def attendre(self, prefixe, delai):
        fin = time.monotonic() + delai
        while time.monotonic() < fin:
            try:
                ligne = self.q.get(timeout=max(0.05, fin - time.monotonic()))
            except queue.Empty:
                break
            if ligne is None:
                return None
            if ligne.startswith(prefixe):
                return ligne
        return None

    def meilleur_coup(self, fen, movetime_ms, delai_s):
        self.envoyer("position fen " + fen)
        self.envoyer("go movetime %d" % movetime_ms)
        fin = time.monotonic() + delai_s
        while time.monotonic() < fin:
            try:
                ligne = self.q.get(timeout=max(0.05, fin - time.monotonic()))
            except queue.Empty:
                break
            if ligne is None:
                return None
            if ligne.startswith("bestmove"):
                morceaux = ligne.split()
                return morceaux[1] if len(morceaux) > 1 else None
        return None

    def fermer(self):
        self.envoyer("quit")
        try:
            self.p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.p.kill()


def jouer_partie(exe_blancs, exe_noirs, nom_blancs, nom_noirs, movetime_ms,
                 plafond_plies, ouverture=""):
    """Joue une partie ; rend (resultat, coups_uci, motif_fin).
    resultat : '1-0', '0-1' ou '1/2-1/2' du point de vue des Blancs."""
    blancs = Engine(exe_blancs, nom_blancs)
    noirs = Engine(exe_noirs, nom_noirs)
    board = chess.Board()
    coups = []
    motif = ""
    try:
        for coup_uci in ouverture.split():
            m = chess.Move.from_uci(coup_uci)
            if m in board.legal_moves:
                board.push(m)
                coups.append(coup_uci)
        while not board.is_game_over(claim_draw=True) and len(coups) < plafond_plies:
            camp_blancs = board.turn == chess.WHITE
            moteur = blancs if camp_blancs else noirs
            adversaire = noirs if camp_blancs else blancs
            delai = movetime_ms / 1000.0 + 10.0
            bm = moteur.meilleur_coup(board.fen(), movetime_ms, delai)
            if bm is None:
                motif = "pas de bestmove (blocage ou plantage) de " + moteur.nom
                return ("0-1" if camp_blancs else "1-0"), coups, motif
            if bm == "0000":
                motif = "bestmove nul de " + moteur.nom
                return ("0-1" if camp_blancs else "1-0"), coups, motif
            try:
                m = chess.Move.from_uci(bm)
            except ValueError:
                motif = "bestmove illisible '%s' de %s" % (bm, moteur.nom)
                return ("0-1" if camp_blancs else "1-0"), coups, motif
            if m not in board.legal_moves:
                motif = "COUP ILLEGAL %s joue par %s" % (bm, moteur.nom)
                return ("0-1" if camp_blancs else "1-0"), coups, motif
            board.push(m)
            coups.append(bm)
        if board.is_checkmate():
            motif = "mat"
            return ("0-1" if board.turn == chess.WHITE else "1-0"), coups, motif
        if board.is_stalemate():
            motif = "pat"
        elif board.is_insufficient_material():
            motif = "matériel insuffisant"
        elif board.can_claim_fifty_moves():
            motif = "règle des 50 coups"
        elif board.can_claim_threefold_repetition():
            motif = "triple répétition"
        elif len(coups) >= plafond_plies:
            motif = "plafond de %d demi-coups" % plafond_plies
        else:
            motif = "fin de partie"
        return "1/2-1/2", coups, motif
    finally:
        blancs.fermer()
        noirs.fermer()


def ecrire_pgn(chemin, parties):
    """parties : liste de (en_tetes, coups_uci, resultat)."""
    with open(chemin, "w", encoding="utf-8") as f:
        for entetes, coups, resultat in parties:
            game = chess.pgn.Game()
            for k, v in entetes.items():
                game.headers[k] = v
            game.headers["Result"] = resultat
            noeud = game
            board = chess.Board()
            for cu in coups:
                m = chess.Move.from_uci(cu)
                if m not in board.legal_moves:
                    break
                noeud = noeud.add_variation(m)
                board.push(m)
            f.write(str(game) + "\n\n")


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ""
    if mode == "partie":
        exe_a, exe_b = sys.argv[2], sys.argv[3]
        movetime = int(sys.argv[4]) if len(sys.argv) > 4 else 200
        plafond = int(sys.argv[5]) if len(sys.argv) > 5 else 300
        res, coups, motif = jouer_partie(exe_a, exe_b, "A", "B", movetime, plafond)
        print("resultat: %s (%s) en %d demi-coups" % (res, motif, len(coups)))
        print("coups:", " ".join(coups))
        ecrire_pgn("derniere_partie.pgn", [({"Event": "porte 4", "White": exe_a, "Black": exe_b}, coups, res)])
        print("PGN: derniere_partie.pgn")
    elif mode == "match":
        exe_a, exe_b = sys.argv[2], sys.argv[3]
        nb = int(sys.argv[4])
        movetime = int(sys.argv[5])
        sortie = sys.argv[6]
        plafond = int(sys.argv[7]) if len(sys.argv) > 7 else 300
        parties = []
        score_a = 0.0
        for g in range(nb):
            ouverture = OPENINGS[(g // 2) % len(OPENINGS)]
            if g % 2 == 0:
                eb, en_, nb_nom, nn_nom = exe_a, exe_b, "A", "B"
            else:
                eb, en_, nb_nom, nn_nom = exe_b, exe_a, "B", "A"
            res, coups, motif = jouer_partie(eb, en_, nb_nom, nn_nom, movetime, plafond, ouverture)
            # score du point de vue de A
            if g % 2 == 0:
                score_a += {"1-0": 1.0, "0-1": 0.0, "1/2-1/2": 0.5}[res]
            else:
                score_a += {"1-0": 0.0, "0-1": 1.0, "1/2-1/2": 0.5}[res]
            entetes = {"Event": "match porte 5", "Round": str(g + 1),
                       "White": nb_nom, "Black": nn_nom,
                       "TimeControl": "movetime %d ms" % movetime}
            parties.append((entetes, coups, res))
            print("partie %d/%d : %s (%s, %d demi-coups) — score A: %.1f/%d"
                  % (g + 1, nb, res, motif, len(coups), score_a, g + 1))
            sys.stdout.flush()
        ecrire_pgn(sortie, parties)
        gains = sum(1 for _, _, r in parties if r == "1-0")
        nuls = sum(1 for _, _, r in parties if r == "1/2-1/2")
        print("TERMINE : A marque %.1f/%d (V/N/D du point de vue de A : voir PGN %s)"
              % (score_a, nb, sortie))
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
