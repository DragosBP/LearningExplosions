# Interpretarea graficelor — sectiunea de evaluare cantitativa

Document de lucru: interpretarea fiecarui grafic din evaluarea cantitativa, gata de adaptat in text.
Continua dupa paragraful introductiv (cele trei aspecte: performanta, precizie, diferenta CPU vs GPU).
Limbaj fara diacritice, ca restul lucrarii; graficele citate au diacritice. Pragul de timp real folosit
ca referinta este 60 FPS. Graficele de performanta provin de pe sistemul descris (Windows 11, DirectX 12);
cele de precizie din rulari headless deterministe (independente de placa video).

> Nota de onestitate privind "date experimentale reale": precizia NU este masurata fata de experimente
> proprii, ci fata de corelatii empirice si standarde consacrate (Kinney-Graham, Kingery-Bulmash, Karlos),
> dintre care Kingery-Bulmash provine din numeroase teste reale cu TNT. Acolo unde metoda analitica
> implementeaza chiar modelul de referinta, comparatia este o **validare a implementarii** (verifica daca
> sistemul reproduce corect standardul), nu o validare independenta. Acest lucru e precizat la fiecare caz.

---

## 1. Performanta: viteza de calcul si memorie (CPU vs GPU)

### 1.1. `perf_obiecte.png` — FPS si memorie in functie de numarul de obiecte (o explozie)
**Ce arata:** in stanga FPS, in dreapta memoria, pe masura ce numarul de cuburi fizice creste de la 0 la
1000, pentru o singura explozie, cu CPU si GPU suprapuse; linia orizontala marcheaza pragul de 60 FPS.
**Interpretare:** scaderea este lina si monotona, de la ~138 FPS (fara obiecte) la ~66 FPS la 1000 de
corpuri rigide — sistemul sustine peste 1000 de obiecte cu mult peste pragul de timp real. Curbele CPU si
GPU se suprapun, fapt asteptat: aruncarea obiectelor este simulare fizica pe CPU, iar comutatorul GPU
influenteaza doar pasul acustic, nu si fizica corpurilor. Concluzie: in acest scenariu costul este dat de
fizica corpurilor, nu de explozie, iar sistemul scaleaza bine cu numarul de obiecte.

### 1.2. `perf_explozii.png` — FPS si memorie in functie de numarul de explozii (obiecte constante)
**Ce arata:** FPS si memoria cand numarul de explozii simultane creste, la numar fix de obiecte, CPU vs GPU.
**Interpretare:** rezultatul de baza al comparatiei CPU/GPU — un **punct de echilibru (crossover) in jurul a
~10 explozii simultane**. La putine explozii CPU este mai rapid (1 explozie: ~116 vs ~109 FPS), pentru ca
dispecerizarea catre GPU are un cost fix de pornire; la multe explozii GPU castiga (13 explozii: ~42 vs
~26 FPS), pentru ca lucrul acustic se paralelizeaza eficient. In plus, memoria pe GPU creste mult mai repede
(~3.6 -> 4.6 GB pe parcursul testului, fata de ~+0.15 GB pe CPU), fiecare grila acustica de pe placa video
consumand resurse suplimentare. Concluzie: GPU este backend-ul potrivit pentru scene dense, cu multe
explozii simultane; CPU pentru scene rare.

### 1.3. `perf_ambele_fps.png` — harta de caldura FPS pe (numar explozii x numar obiecte)
**Ce arata:** FPS-ul (median) pe doua axe simultan — explozii si obiecte — cate o harta pentru CPU si GPU.
**Interpretare:** scaderea este monotona pe ambele axe; cel mai bun caz (1 explozie, 0 obiecte) ~127 FPS pe
CPU, cel mai incarcat (8 explozii, 800 obiecte) ~38 FPS. GPU este mai bun in coltul greu (8/800: ~44 vs
~38 FPS), consecvent cu punctul de echilibru din 1.2. Regiunea verde delimiteaza plaja de incarcare in care
sistemul ramane in timp real (>= 60 FPS) — practic, "anvelopa" de utilizare in timp real.

### 1.4. `perf_grila_3d.png` — FPS in functie de rezolutia grilei acustice (harta de caldura, CPU si GPU)
**Ce arata:** doua harti de caldura (CPU si GPU) cu FPS-ul (culoare) in functie de dimensiunea celulei
(axa X) si extinderea grilei (axa Y); in fiecare casuta sunt trecute FPS-ul si numarul de celule de voxeli
(costul real). Casuta gri "sarit (buget)" inseamna ca pasul acustic a fost sarit pe CPU, bugetul de celule
fiind depasit.
**Interpretare:** ilustreaza compromisul realism <-> cost. Pe CPU, FPS-ul scade puternic cu numarul de
celule: de la ~113 FPS pe o grila grosiera (50 cm, 4k celule) la ~49 FPS la 149k celule, iar grila cea mai
fina (15 cm / 8 m, ~1.2M celule) este sarita complet (CPU nu o poate rula in buget). GPU se degradeaza mult
mai lent si ruleaza inclusiv grila de 1.2M celule la ~60 FPS. Punctul de echilibru apare la grile mari: la
149k celule GPU (~57 FPS) il depaseste deja pe CPU (~49 FPS), iar la grila maxima diferenta devine categorica
(GPU ~60 FPS vs CPU sarit). Concluzie: GPU se amortizeaza exact unde trebuie — campuri mari si fine, acolo
unde se cere cel mai mult realism; la grile mici CPU ramane competitiv sau usor mai bun.

### 1.5. `perf_defalcare_cadru.png` — descompunerea timpului pe cadru (solver / voxel / rest)
**Ce arata:** timpul unui cadru descompus pe etape — solver analitic, pas voxel acustic, restul cadrului —
la nivelul cel mai incarcat, CPU vs GPU.
**Interpretare:** solverul analitic este neglijabil (~0.1-0.5 ms). Pe CPU, felia "voxel" reprezinta costul
acustic, cronometrat pe firul de joc. **Pe GPU nu exista felie voxel separata**: pasul acustic ruleaza pe
placa video, in afara firului de joc, deci costul lui apare in timpul total al cadrului (in "restul
cadrului"), nu in `voxel_ms`. De aceea barele se compara prin inaltimea totala, nu felie cu felie (precizare
inclusa si in adnotarea graficului). Aceasta explica de ce, pe GPU, etapa acustica "dispare" din masuratoarea
pe firul de joc — nu pentru ca ar fi gratuita, ci pentru ca s-a mutat pe placa video.

### 1.6. `perf_compromis_hibrid.png` — doar analitic vs analitic + acustic (timp total pe cadru)
**Ce arata:** timpul total pe cadru pentru varianta doar-analitica fata de metoda hibrida completa
(analitic + acustic), pe CPU si GPU.
**Interpretare:** cuantifica "costul realismului". Pentru 2 explozii, metoda acustica adauga doar ~0.3
ms/cadru pe CPU (~108 -> ~104 FPS) si ~0.65 ms pe GPU (~102 -> ~96 FPS). Concluzie: constientizarea
geometriei prin metoda acustica costa doar cateva procente din timpul cadrului — exact argumentul numeric
pentru pozitionarea sistemului la mijloc, intre viteza pura si realism fizic.

---

## 2. Precizia fata de corelatii si standarde de referinta
(Vezi nota de onestitate de la inceput: comparatia se face cu modele empirice / standarde, nu cu experimente
proprii; unde sistemul implementeaza chiar modelul de referinta, e o validare a implementarii.)

### 2.1. `acuratete_pso_freeair.png` (+ tabelul `tabel_pso_modele.tex`) — suprapresiune in camp liber, multi-model
**Ce arata:** suprapresiunea de varf in camp liber data de modelul implementat (Kinney-Graham) suprapusa
peste alte patru corelatii publicate (Mills, Brode, Sadovsky, Henrych), cu un subgrafic al abaterii
procentuale; tabelul da aceleasi valori la Z = 1, 2, 5, 10, plus abaterea intre modele.
**Interpretare:** curbele se grupeaza strans in campul mediu si indepartat (Z ~ 1-20) si se desfac in campul
apropiat. Modelul implementat se incadreaza in consensul din literatura. Abaterea intre modele scade de la
~88% la Z=1 la ~17% la Z=5-10; desfacerea din campul apropiat reflecta incertitudinea cunoscuta a socului
puternic in literatura, nu o eroare de implementare. Concluzie: modelul ales nu este un caz izolat, ci unul
dintre modelele acceptate, in acord cu celelalte acolo unde si ele sunt de acord intre ele.

### 2.2. `acuratete_pso_surface.png` — suprapresiune la sol (emisferica) fata de Kingery-Bulmash
**Ce arata:** curba de suprapresiune la sol (emisferica) a modelului, trecuta prin 15 puncte de referinta
Kingery-Bulmash independente (Z = 0.2-40).
**Interpretare:** curba trece prin fiecare punct; modelul reproduce standardul Kingery-Bulmash cu o eroare
**mediana de 0.1% (maxim 0.4%)**. Deoarece metoda analitica implementeaza chiar Kingery-Bulmash, aceasta este
o validare a implementarii fata de o implementare independenta a aceluiasi standard (ancorele provin dintr-un
pachet separat, bazat pe coeficientii Swisdak 1994) — deci nu o comparatie circulara.

### 2.3. `acuratete_fdtd_vs_analitic.png` — solverul numeric FDTD fata de legea ideala 1/R^2
**Ce arata:** atenuarea normalizata a impulsului (flux de impuls) data de solverul numeric FDTD fata de legea
ideala de imprastiere sferica (1/R^2), in functie de raza.
**Interpretare:** cele doua curbe se suprapun, cu o eroare <= ~2.3%. Solverul numeric reproduce corect
imprastierea sferica in camp liber, deci este precis pentru propagarea liniara. Comparatia nu se face
intentionat cu Kinney-Graham: atenuarea mai rapida din campul apropiat al acelei corelatii este un efect
neliniar pe care un solver acustic liniar nu il capteaza — o limitare documentata, nu o eroare a solverului.
Acesta este singurul test de precizie cu adevarat independent de modelul analitic (compara solverul numeric
cu o lege fizica, nu cu un model pe care tot el il implementeaza).

### 2.4. `acuratete_impuls.png` — impulsul de difractie i+(Z), normalizat, fata de Kinney-Graham
**Ce arata:** impulsul de difractie i+(Z) calculat (integrala Friedlander) fata de Kinney-Graham, normalizat
(ancorat la Z ~ 5), cu subgrafic de abatere.
**Interpretare:** formele se suprapun in campul indepartat — integrala Friedlander reproduce tendinta de
atenuare Kinney-Graham. Divergenta din campul apropiat (Z ~ 0.5-2) provine din comportamentul nemonoton al
lui i+, in regiunea de soc puternic cea mai putin sigura. Normalizarea (la o raza din camp indepartat) elimina
constanta de scara neverificata a formulei Kinney-Graham, comparand doar **forma** atenuarii, care depinde de
termenii structurali confirmati.

### 2.5. `acuratete_decadere.png` — coeficientul de decadere b(Z) fata de Karlos 2016
**Ce arata:** coeficientul de decadere b(Z) calculat (Karlos) fata de valorile de ancora publicate de
Karlos 2016 (b ~ 2.49 / 2.42 la Z=2).
**Interpretare:** curba trece prin valoarea de granita publicata, confirmand ca implementarea reproduce sursa
citata (validare a implementarii, intrucat sistemul implementeaza modelul Karlos).

### 2.6. `calibrare_aruncare.png` — impulsul net de aruncare (calibrare)
**Ce arata:** impulsul de difractie i+ fata de impulsul net de aruncare i_net (motorul aruncarii), cu
impulsul negativ reflectat Rigby 2014 (ec.4) afisat ca reper.
**Interpretare:** este o **calibrare, nu o validare de precizie**. In campul apropiat domina drag-ul patratic
(i_net mult mai mare decat i+), iar in campul indepartat cele doua converg. Atentie la marime: referinta
Rigby este impuls **negativ reflectat** (emisferic la sol), o marime **diferita** de impulsul incident in
camp liber al modelului — afisata ca reper de forma / ordin de marime pentru termenul de suctiune, nu ca
validare directa de valoare (precizare inclusa si in adnotarea graficului).

---

## 3. Diferenta de valori intre calculul pe CPU si pe GPU (paritate)

### 3.1. `acuratete_paritate_gpu.png` (+ tabelul `tabel_paritate_gpu.tex`)
**Ce arata:** pentru fiecare caz de test, eroarea relativa dintre backend-ul GPU si solverul CPU de referinta,
raportata la toleranta proprie a cazului (axa logaritmica; linia punctata la 1 inseamna toleranta; sub 1 =
trece). Tabelul da erorile brute, toleranta si rezultatul fiecarui caz.
**Interpretare:** toate cele 10 cazuri trec, cu erori cu ordine de marime sub toleranta — leapfrog FDTD
~2e-7, camp de blast ~3e-8, iar la impuls + presiune cel mai mare caz este ~3.5e-4 (de ~3 ori sub toleranta).
Concluzie: backend-ul GPU reproduce solverul CPU pana la precizia numerica. Raspunsul la a treia intrebare a
evaluarii este, asadar, ca **practic nu exista diferenta de valori** intre calculul pe CPU si cel pe GPU —
castigul de performanta al GPU (sectiunea 1) nu vine cu niciun cost de precizie.

---

## Concluzie (sinteza celor trei aspecte)
Nucleul analitic este ieftin peste tot (sub o milisecunda pe cadru), iar metoda acustica, care aduce
constientizarea geometriei, adauga doar cateva procente din timpul cadrului. Pe placa video, backend-ul GPU
depaseste CPU la incarcari mari (~10 explozii simultane si grilele cele mai fine) si **fara pierdere de
precizie** (paritate la nivel numeric). Sistemul ramane in timp real (>= 60 FPS) pana la sarcini consistente
de obiecte si explozii. Recomandarea practica de configurare: CPU pentru scene rare, GPU pentru scene dense,
cu multe explozii sau grile acustice fine.
