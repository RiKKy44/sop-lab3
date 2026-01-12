#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>

#define ERR(source) (perror(source), fprintf(stderr, "%s:%d\n", __FILE__, __LINE__), exit(EXIT_FAILURE))

typedef unsigned int UINT;

//Pudelko na dane dla watkow
typedef struct{
    pthread_t tid;
    
    //Dane do liczenia
    int *L;
    int threads_count;
    int *not_checked_count; //Ilu jeszcze nie sprawdzilo
    pthread_mutex_t *mxL;   //Klodka do licznika L
    UINT seed;              //Ziarno do losowania

    //Dane do zamykania 
    bool *pQuitFlag;              //Czy konczyc?
    pthread_mutex_t *pmxQuitFlag; //Klodka do flagi wyzej
    sigset_t *pMask;              //Maska sygnalow (tylko dla watku sygnalowego)
} shared_data;

void ReadArguments(int argc, char **argv, int *n);
void initialize(int n, shared_data* args);
void *division_check(void* args);
void *signal_handling(void *voidArgs); 

int main (int argc, char** argv){
    int n = 0;
    ReadArguments(argc, argv, &n);

    // 1 Blokujemy CTRL+C (SIGINT)
    //wszystkie watki potem beda mialy zblokowany sigint
    sigset_t mask, oldMask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT); 
    if (pthread_sigmask(SIG_BLOCK, &mask, &oldMask)) ERR("Nie udalo sie zablokowac sygnalu");

    pthread_mutex_t mxL = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_t mxQuitFlag = PTHREAD_MUTEX_INITIALIZER;
    bool quitFlag = false; // Na poczatku false bo chcemy pracowac
    int L = 1;
    int not_checked = n;
    
    srand(time(NULL));
    
    // Rezerwujemy pamiec dla N watkow
    shared_data *args = (shared_data *)malloc(sizeof(shared_data) * n);
    if(!args) ERR("malloc padl");

    for(int i = 0; i < n; i++){
        args[i].seed = (UINT)rand();
        args[i].L = &L;
        args[i].threads_count = n; 
        args[i].not_checked_count = &not_checked;
        args[i].mxL = &mxL;
        
        args[i].pQuitFlag = &quitFlag;
        args[i].pmxQuitFlag = &mxQuitFlag;
        args[i].pMask = NULL; 
    }

    initialize(n, args);

    //thread only for signal handling
    pthread_t signal_tid;
    shared_data signal_args;
    signal_args.pMask = &mask; 
    signal_args.pQuitFlag = &quitFlag;
    signal_args.pmxQuitFlag = &mxQuitFlag;
    
    if(pthread_create(&signal_tid, NULL, signal_handling, &signal_args)) 
        ERR("Blad tworzenia watku sygnalowego");

    printf("Program dziala. Wcisnij Ctrl+C zeby zakonczyc.\n");

    while(true){
        // Najpierw sprawdzamy czy ktos nie kazal konczyc
        pthread_mutex_lock(&mxQuitFlag); 
        if(quitFlag){
            pthread_mutex_unlock(&mxQuitFlag); 
            break; 
        }
        pthread_mutex_unlock(&mxQuitFlag);

        //0.1s
        usleep(100000);

        // Tutaj czekamy az wszystkie watki skoncza robote z obecnym L
        bool local_quit = false;
        
        while(true){
            pthread_mutex_lock(&mxQuitFlag);
            if(quitFlag) local_quit = true;
            pthread_mutex_unlock(&mxQuitFlag);
            
            if(local_quit) break; 

            pthread_mutex_lock(&mxL);
 
            if(not_checked == 0){
                L++; 
                not_checked = n; 
                pthread_mutex_unlock(&mxL);
                break; 
            }
            else{
                pthread_mutex_unlock(&mxL);
                usleep(1000); 
            }
        }
        if(local_quit) break;
    }

    printf("\nKonczenie pracy... Czekam na watki.\n");

    // Czekamy na watki
    pthread_join(signal_tid, NULL);
    for(int i = 0; i < n; i++){
        pthread_join(args[i].tid, NULL);
    }

    free(args);
    //sciagamy maske
    pthread_sigmask(SIG_UNBLOCK, &mask, &oldMask);
    
    printf("Wszystko posprzatane.\n");
    return EXIT_SUCCESS;
}

void *signal_handling(void *voidArgs)
{
    shared_data *args = (shared_data *)voidArgs;
    int signo;
    
    // Siedzimy tu i czekamy az system rzuci Ctrl+C
    if (sigwait(args->pMask, &signo)) ERR("sigwait sie wywalil");
    
    if (signo == SIGINT) {
        pthread_mutex_lock(args->pmxQuitFlag);
        *args->pQuitFlag = true;
        pthread_mutex_unlock(args->pmxQuitFlag);
    }
    
    return NULL;
}

void *division_check(void* voidArgs){
    shared_data *args = voidArgs;
    // Losujemy liczbe 2-100
    int m = (rand_r(&args->seed) % 99) + 2; 
    printf("Watek %lu: Moj mnoznik to %d\n", pthread_self(), m);
    
    int last_L = 0;

    while(true){
        pthread_mutex_lock(args->pmxQuitFlag);
        if(*args->pQuitFlag){
            pthread_mutex_unlock(args->pmxQuitFlag);
            break; 
        }
        pthread_mutex_unlock(args->pmxQuitFlag);

        pthread_mutex_lock(args->mxL);
        if(*args->L > last_L){
            if(*args->L % m == 0){
                printf("Bingo! %d dzieli sie przez %d (Watek %lu)\n", *args->L, m, pthread_self());
            }
            last_L = *args->L;
            (*args->not_checked_count)--;
        }
        pthread_mutex_unlock(args->mxL);
        
        usleep(1000);
    }
    return NULL;
}

void ReadArguments(int argc, char **argv, int *n){
    if(argc != 2) { 
        fprintf(stderr, "Uzycie: %s N\n", argv[0]); 
        exit(EXIT_FAILURE); 
    }
    *n = atoi(argv[1]);
    if(*n <= 0) { 
        printf("N musi byc wieksze od zera\n"); 
        exit(EXIT_FAILURE); 
    }
}

void initialize(int n, shared_data* args){
    for(int i = 0; i < n; i++){
        if(pthread_create(&args[i].tid, NULL, division_check, &args[i])) 
            ERR("Nie udalo sie stworzyc watku");
    }
}