-- ===========================================================
-- Title		:	usp_ReserveBid
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-04
-- Description	:	ÀÔÂû µî·Ï ¿¹¾à
-- ===========================================================
CREATE PROCEDURE dbo.usp_ReserveBid
(
	@ConcurrentBidCount	INT,
	@SaleID				BIGINT,
	@BidderWID			SMALLINT,
	@BidderPCID			BIGINT,
	@BidderAccountID	UNIQUEIDENTIFIER,
	@BidderWorldName	NVARCHAR(32),
	@BidderName			NVARCHAR(32),
	@BidPrice			BIGINT,
	@NewBidID			BIGINT	OUTPUT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	SET	@NewBidID = 0;
	
	DECLARE	@INIT_TRANCOUNT						INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS						INT = 0,
			@ERR_FAILURE						INT = 1,
			@ERR_EXCEEDED_CONCURRENT_BID_COUNT	INT = 2,
			@ERR_ALREADY_RESERVED				INT = 3;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@ConcurrentBidCount, -1) < 0
				OR	ISNULL(@SaleID, -1) <= 0
				OR	ISNULL(@BidderWID, -1) <= 0
				OR	ISNULL(@BidderPCID, -1) <= 0
				OR	@BidderAccountID IS NULL
				OR	ISNULL(@BidderWorldName, N'') = N''
				OR	ISNULL(@BidderName, N'') = N''
				OR	ISNULL(@BidPrice, -1) <= 0	)	BEGIN
			DECLARE	@gameAccountIdStr	NCHAR(36) = CAST(@BidderAccountID AS NCHAR(36));
			RAISERROR(N'invalid parameter, concurrentBidCount:%d, saleId:0x%I64X, bidderWid:%d, bidderPcId:0x%I64X, bidderAccountId:%s, bidderWorldName:%s, bidderName:%s, bidPrice:%I64d', 16, @ERR_FAILURE,
											@ConcurrentBidCount, @SaleID, @BidderWID, @BidderPCID, @gameAccountIdStr, @BidderWorldName, @BidderName, @BidPrice);
		END
		
		-- Check concurrent bid count
		IF	(@ConcurrentBidCount > 0)	BEGIN
			DECLARE	@currentBidCount	INT	= 0;
			
			SELECT	@currentBidCount = COUNT(1)
			FROM	dbo.Bid
			WHERE	BidStatus	IN (1, 2)	-- ¿¹¾à Áß, ÀÔÂû Áß
			AND		BidderPCID	= @BidderPCID;
			
			IF	(@currentBidCount >= @ConcurrentBidCount)
				RAISERROR(N'exceeded concurrent bid count, bidderPcId:0x%I64X, concurrentBidCount:%d, currentBidCount:%d', 16, @ERR_EXCEEDED_CONCURRENT_BID_COUNT, 
														   @BidderPCID, @ConcurrentBidCount, @currentBidCount);
		END
		
		IF	EXISTS	(	SELECT	1
						FROM	dbo.Bid
						WHERE	SaleID		= @SaleID
						AND		BidStatus	IN (1, 2)
						AND		BidderPCID	= @BidderPCID	)
			RAISERROR(N'already bid, saleId:0x%I64X, bidderPcId:0x%I64X', 16, @ERR_ALREADY_RESERVED, @SaleID, @BidderPCID);
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			DECLARE	@registrationTime	DATETIME = GETDATE();
			
			INSERT INTO dbo.Bid(
				SaleID,
				BidderWID,
				BidderPCID,
				BidderAccountID,
				BidderWorldName,
				BidderName,
				BidPrice,
				BidStatus,
				RegistrationTime,
				LastStatusUpdateTime
			)
			SELECT	@SaleID,
					@BidderWID,
					@BidderPCID,
					@BidderAccountID,
					@BidderWorldName,
					@BidderName,
					@BidPrice,
					1,
					@registrationTime,
					@registrationTime
			FROM	dbo.Sale
			WHERE	SaleID		= @SaleID
			AND		SaleType	= 1		-- °æ¸Å
			AND		SellerPCID	!= @BidderPCID
			AND		@BidPrice >=	CASE
										WHEN	TopBidPrice IS NULL	THEN	SalePrice
										ELSE	TopBidPrice + BidUnitPrice
									END
			AND		SaleStatus	= 2;	-- ÆÇ¸Å Áß
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'failed to reserve bid, saleId:0x%I64X, bidderPcId:0x%I64X, bidPrice:%I64d', 16, @ERR_FAILURE, @SaleID, @BidderPCID, @BidPrice);
			
			SET	@NewBidID = SCOPE_IDENTITY();
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			COMMIT;
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
